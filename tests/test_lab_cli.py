#!/usr/bin/env python3
"""Pruebas de integración de build/lab_cli.exe (presets 0..4, sonda, DMM, JSON, térmica)."""
import json
import os
import hashlib
import subprocess
import sys
import tempfile
from pathlib import Path as FsPath
from zipfile import ZipFile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
CLI = os.path.join(ROOT, "build", "lab_cli.exe")

def run_cli(*args):
    cp = subprocess.run([CLI, *args], capture_output=True, text=True)
    if cp.returncode != 0:
        raise AssertionError(f"lab_cli fallo ({cp.returncode}): {cp.stdout}\n{cp.stderr}")
    return cp.stdout


def rv32f_differential():
    """Comprueba resultados binarios y fflags por la misma CLI que usa el laboratorio."""
    import hashlib
    import random
    import struct
    from collections import Counter
    from fractions import Fraction as F
    from functools import lru_cache

    seed = 0x4C414234
    rng = random.Random(seed)
    modes = "rne rtz rdn rup rmm".split()
    ops = "fadd fsub fmul fdiv fsqrt fmadd fmsub fnmadd fnmsub".split()
    # x4..x31 guardan los flags o resultados. x1, f29..f31 son temporales.
    names = "tp t0 t1 t2 s0 s1 a0 a1 a2 a3 a4 a5 a6 a7 s2 s3 s4 s5 s6 s7 s8 s9 s10 s11 t3 t4 t5 t6".split()
    extreme = (1, 2, 3, 7, 0x00400000, 0x007ffffe, 0x007fffff, 0x00800000, 0x00800001,
               0x33800000, 0x3effffff, 0x3f000000, 0x3f7fffff, 0x3f800000, 0x3f800001,
               0x40000000, 0x4f000000, 0x7f7ffffe, 0x7f7fffff)
    sign = 1 << 31
    inf_bits = 0x7f800000

    def sample():
        bits = rng.choice(extreme) if rng.randrange(3) == 0 else rng.randrange(1, inf_bits)
        return bits | (rng.getrandbits(1) << 31)

    @lru_cache(maxsize=32768)
    def exact(bits):
        # El vecino del máximo finito se trata como 2^128 antes de saturar.
        if bits == inf_bits:
            return F(2)**128
        return F(struct.unpack("!f", struct.pack("!I", bits))[0])

    def quantize(value, mode, root=False):
        # Búsqueda de vecinos entre patrones positivos ordenados. Para raíz se
        # comparan cuadrados racionales, sin usar sqrt ni redondeo de la CPU.
        if not value:
            return (sign if mode == "rdn" else 0), 0  # cancelación exacta
        polarity = sign if value < 0 else 0
        value = abs(value)
        up = (mode == "rdn" and polarity != 0) or (mode == "rup" and not polarity)
        nearest = mode in ("rne", "rmm")

        def threshold(v):
            return v*v if root else v

        if value >= threshold(F(2)**128):
            return polarity | (inf_bits if up or nearest else inf_bits-1), 5
        lo, hi = 0, inf_bits
        while lo + 1 < hi:
            mid = (lo + hi) // 2
            if threshold(exact(mid)) <= value:
                lo = mid
            else:
                hi = mid
        if threshold(exact(lo)) == value:
            return polarity | lo, 0
        if nearest:
            midpoint = threshold((exact(lo) + exact(hi)) / 2)
            up = value > midpoint or (value == midpoint and (mode == "rmm" or lo % 2))
        bits = hi if up else lo
        flags = 5 if bits == inf_bits else 1
        # Detección de pequeñez a 24 bits, antes de limitar el exponente.
        if value < threshold(F(2)**-126):
            limit = F(2)**-126 - (F(2)**-151 if nearest else F(2)**-150 if up else 0)
            if value < threshold(limit) or (up and not nearest and value == threshold(limit)):
                flags |= 2
        return polarity | bits, flags

    def arithmetic(op, mode, a, b, c):
        x, y, z = exact(a), exact(b), exact(c)
        if op == "fsqrt":
            return quantize(x, mode, root=True)
        if op == "fadd":
            value = x + y
        elif op == "fsub":
            value = x - y
        elif op == "fmul":
            value = x * y
        elif op == "fdiv":
            value = x / y
        else:
            product = -x*y if op in ("fnmadd", "fnmsub") else x*y
            value = product - z if op in ("fmsub", "fnmadd") else product + z
        return quantize(value, mode)

    def to_integer(bits, mode, unsigned):
        x = exact(bits)
        lower, upper = (0, 2**32 - 1) if unsigned else (-sign, sign - 1)
        v = {"rne": round(x), "rtz": int(x), "rdn": x // 1, "rup": -((-x) // 1),
             "rmm": (-1 if x < 0 else 1) * ((abs(x) + F(1, 2)) // 1)}[mode]
        if not lower <= v <= upper:
            return max(lower, min(upper, v)) & 0xffffffff, 16
        return v & 0xffffffff, int(x != v)

    def from_integer(bits, mode, unsigned):
        value = bits if unsigned or bits < sign else bits - 2**32
        return quantize(F(value), mode) if value else (0, 0)

    def run(lines):
        out = json.loads(run_cli("--riscv", "\n".join([".text"] + lines) + "\n"))
        if out["faulted"] or not out["halted"]:
            raise AssertionError(f"RV32F: {out['fault']}")
        return out

    def verify(case, got, expected):
        if got != expected:
            raise AssertionError(f"RV32F {case}: (bits, fflags) {got} != {expected}")

    cases = []
    for op in ops:
        for k in range(80):
            a, b, c = sample(), sample(), sample()
            if op == "fsqrt":
                a &= 0x7fffffff
            if k % 10 == 0 and op in ("fadd", "fsub"):
                b = a ^ (sign if op == "fadd" else 0)
            if k == 1 and op == "fmul":
                a, b = 0x00800000, 0x3f7fffff
            if k == 2 and op == "fmul":
                a, b = 0x7f7fffff, 0x3f800001
            if k == 3 and op == "fmadd":
                a, b, c = 0x3f800001, 0x3f7ffffe, 0xbf800000
            if k == 4 and op == "fmadd":
                a, b, c = 0x7f7fffff, 0x40000000, 0xff7fffff
            cases.extend((op, mode, a, b, c) for mode in modes)
    histogram, digest = Counter(), hashlib.sha256()
    for start in range(0, len(cases), 28):
        group, asm = cases[start:start+28], []
        for i, (op, mode, a, b, c) in enumerate(group):
            for j, value in enumerate((a, b, c)):
                asm += [f"li x1,0x{value:08x}", f"fmv.w.x f{29+j},x1"]
            args = "f29" if op == "fsqrt" else "f29,f30" if op in ops[:4] else "f29,f30,f31"
            asm += ["fsflagsi 0", f"{op}.s f{i},{args},{mode}", f"frflags x{i+4}"]
        out = run(asm)
        for i, case in enumerate(group):
            got = out["freg_bits"][i], out["regs"][names[i]]
            verify(case, got, arithmetic(*case))
            histogram[got[1]] += 1
            digest.update(struct.pack("!II", *got))

    float_bits = list(extreme) + [0xbf000000, 0xcf000000, 0xcf000001, 0x4effffff, 0x4f800000]
    float_bits.extend(sample() for _ in range(88))
    rng.seed(seed)
    word_bits = [0, 1, 2, 3, 0x7fffffff, 0x80000000, 0xffffffff]
    for n in range(24, 32):
        word_bits.extend(2**n + d for d in (-1, 0, 1, 3, 4, 5, 31, 32, 33, 63, 64, 65, 127, 128, 129))
    word_bits.extend(rng.getrandbits(32) for _ in range(53))
    sizes = []
    for inputs, integer_dest in [(float_bits, True), (word_bits, False)]:
        vectors = [(b, m, u) for b in inputs for m in modes for u in (False, True)]
        sizes.append(len(vectors))
        chunk = 14 if integer_dest else 28
        for start in range(0, len(vectors), chunk):
            group, asm = vectors[start:start+chunk], []
            for i, (b, mode, unsigned) in enumerate(group):
                word = "wu" if unsigned else "w"
                asm += [f"li x1,0x{b:08x}", "fsflagsi 0"]
                if integer_dest:
                    asm += ["fmv.w.x f2,x1", f"fcvt.{word}.s x{i+4},f2,{mode}", f"frflags x{i+18}"]
                else:
                    asm += [f"fcvt.s.{word} f{i},x1,{mode}", f"frflags x{i+4}"]
            out = run(asm)
            for i, case in enumerate(group):
                if integer_dest:
                    got = out["regs"][names[i]] & 0xffffffff, out["regs"][names[i+14]]
                    verify(case, got, to_integer(*case))
                else:
                    got = out["freg_bits"][i], out["regs"][names[i]]
                    verify(case, got, from_integer(*case))

    # Comprobar la colisión a 64 instrucciones, no a 63/65, sin consultar el
    # predictor internamente. La segunda rama no se toma en los tres casos.
    for distance in (63, 64, 65):
        out = run(["beq zero,zero,target"] + ["nop"]*(distance-1) + ["target: bne zero,zero,done", "done: nop"])
        verify(("BHT", distance), (out["bht_predictions"], out["bht_correct"]), (2, 0 if distance == 64 else 1))
    out = run(["li t0,5", "loop: addi t0,t0,-1", "bne t0,zero,loop", "lw t1,0(gp)",
               "lw t1,4(gp)", "lw t1,32(gp)", "lw t1,2048(gp)", "lw t1,0(gp)"])
    verify("BHT", (out["bht_predictions"], out["bht_correct"]), (5, 3))
    verify("L1D", (out["l1d_hits"], out["l1d_misses"]), (1, 4))
    verify("L1I", (out["l1i_hits"], out["l1i_misses"]), (15, 1))
    return {"seed": hex(seed), "operations": ops, "modes": modes, "arithmetic": len(cases),
            "arithmetic_sha256": digest.hexdigest(), "arithmetic_fflags_histogram": dict(histogram),
            "fcvt_w_or_wu_s": sizes[0], "fcvt_s_w_or_wu": sizes[1], "total": len(cases) + sum(sizes),
            "mismatches": 0, "branch_aliases_in_instructions": [63, 64, 65],
            "branch_5_iterations_correct": out["bht_correct"], "l1i_hits_misses": [out["l1i_hits"], out["l1i_misses"]],
            "l1d_hits_misses": [out["l1d_hits"], out["l1d_misses"]]}


def gdsii_roundtrip(destination):
    """Decode actual outputs, without using the native GDSII decoder as oracle."""
    import hashlib
    import math
    import struct
    import xml.etree.ElementTree as ET
    from pathlib import Path

    def require(ok, message):
        if not ok:
            raise AssertionError("GDSII: " + message)

    # Reference CMOS_INV_X1 mask, in 1 nm DBUs: layer, type, left, bottom, right, top.
    expected = [
        (1, 0, 0, 1200, 1600, 2600), (2, 0, 300, 1500, 1300, 2300),
        (2, 0, 300, 300, 1300, 800), (3, 0, 735, 100, 865, 2500),
        (4, 0, 420, 1820, 560, 1960), (4, 0, 1040, 1820, 1180, 1960),
        (4, 0, 420, 480, 560, 620), (4, 0, 1040, 480, 1180, 620),
        (5, 0, 1000, 420, 1220, 2020), (5, 0, 360, 1760, 620, 2500),
        (5, 0, 360, 100, 620, 680),
    ]

    def decode(raw, cell):
        offset = 0

        def record(tag, payload_length):
            nonlocal offset
            require(offset + 4 <= len(raw), f"missing record 0x{tag:04x}")
            length, actual = struct.unpack_from(">HH", raw, offset)
            require(actual == tag and length == payload_length + 4 and offset + length <= len(raw),
                    f"record at byte {offset}: expected tag 0x{tag:04x} and {payload_length} data bytes")
            offset += length
            return raw[offset-payload_length:offset]

        def string_record(tag, value):
            padded = value.encode("ascii") + b"\0" * (len(value) % 2)
            require(record(tag, len(padded)) == padded, f"wrong name or padding: {value}")

        def real8(buf):
            # Calma REAL8: sign/excess-64 radix-16 exponent, 56-bit fraction.
            require(0 < buf[0] < 128 and buf[1] >= 16, "nonpositive/non-normalized unit")
            return math.ldexp(int.from_bytes(buf[1:], "big"), 4 * (buf[0] - 64) - 56)

        require(record(0x0002, 2) == b"\x02\x58", "not version 600")
        record(0x0102, 24)  # BGNLIB: two timestamps
        string_record(0x0206, "TEC_PDK_130")
        units = record(0x0305, 16)
        require(math.isclose(real8(units[:8]), 1e-3, rel_tol=1e-14) and
                math.isclose(real8(units[8:]), 1e-9, rel_tol=1e-14), "incorrect DBU")
        record(0x0502, 24)
        string_record(0x0606, cell)
        boxes = []
        for _ in expected:
            record(0x0800, 0)
            layer, = struct.unpack(">H", record(0x0D02, 2))
            datatype, = struct.unpack(">H", record(0x0E02, 2))
            xy = struct.unpack(">10i", record(0x1003, 40))
            x0, y0, x1, y1 = xy[0], xy[1], xy[2], xy[5]
            require(x0 < x1 and y0 < y1 and xy == (x0, y0, x1, y0, x1, y1, x0, y1, x0, y0),
                    f"open, mirrored, or nonrectangular polygon {xy}")
            boxes.append((layer, datatype, x0, y0, x1, y1))
            record(0x1100, 0)
        record(0x0700, 0)
        record(0x0400, 0)
        require(offset == len(raw) and boxes == expected, "unexpected trailing data or geometry")
        return boxes

    def svg_boxes(path, cell):
        root = ET.parse(path).getroot()
        ns = "{http://www.w3.org/2000/svg}"
        require(root.findtext(ns + "title") == cell, "wrong SVG cell")
        group = root.find(ns + "g[@id='boundaries']")
        require(group is not None and group.get("data-dbu-nm") == "1", "missing 1 nm layer group")
        matrix = group.attrib["transform"]
        require(matrix.startswith("matrix(") and matrix.endswith(")"), "missing viewport transform")
        sx, b, c, sy, dx, dy = map(float, matrix[7:-1].split())
        require(sx > 0 and sx == -sy and b == c == 0, "distorted SVG viewport")
        boxes = []
        for rect in group:
            require(rect.tag == ns + "rect" and "transform" not in rect.attrib, "unexpected SVG primitive")
            layer, dtype, x, y, w, h = (int(rect.attrib[key]) for key in
                                         ("data-layer", "data-datatype", "x", "y", "width", "height"))
            require(0 <= x*sx + dx < (x+w)*sx + dx <= int(root.attrib["width"]) and
                    0 <= (y+h)*sy + dy < y*sy + dy <= int(root.attrib["height"]), "clipped SVG")
            boxes.append((layer, dtype, x, y, x+w, y+h))
        return boxes

    directory = Path(destination).resolve() / "gdsii"
    directory.mkdir()  # Refuse to overwrite an earlier evidence set.
    cell = "INV_TEC_TEST"
    binary, svg, report = [directory / ("diseño." + suffix) for suffix in ("gds", "svg", "json")]
    run_cli("--v4-gdsii", cell, "--v4-gdsii-out", binary, "--v4-gdsii-svg", svg, "--out", report)
    meta = json.loads(report.read_text("utf-8"))
    raw = binary.read_bytes()
    require(meta["ok"] and meta["gdsWritten"] and meta["gdsBytes"] == len(raw) and
            meta["bytes"] == svg.stat().st_size and meta["cellName"] == cell and meta["drcClean"] and
            meta["lvsMatched"] and meta["inputRectCount"] == meta["parsedBoundaryCount"] == len(expected),
            "JSON does not describe exported files")
    boxes = decode(raw, cell)
    require(boxes == svg_boxes(svg, cell), "different binary and SVG geometries")

    # Also exercise standalone commands with the odd-length, NUL-padded default cell.
    with tempfile.TemporaryDirectory() as work:
        g = Path(work) / "default.gds"
        s = Path(work) / "default.svg"
        a = json.loads(run_cli("--v4-gdsii-out", g))
        b = json.loads(run_cli("--v4-gdsii-svg", s))
        require(a["gdsBytes"] == g.stat().st_size and b["bytes"] == s.stat().st_size and
                decode(g.read_bytes(), "CMOS_INV_X1") == svg_boxes(s, "CMOS_INV_X1"), "standalone exports")
        original = (g.read_bytes(), s.read_bytes())
        empty = subprocess.run([CLI, "--v4-gdsii", "", "--v4-gdsii-out", g, "--v4-gdsii-svg", s],
                               cwd=work, capture_output=True)
        require(empty.returncode == 2 and empty.stderr.strip() == b"Indique el nombre de la celda." and
                (g.read_bytes(), s.read_bytes()) == original, "empty name used default or altered previous files")
        negative = [
            ("--v4-gdsii", "BAD CELL", "--v4-gdsii-out", g, "--v4-gdsii-svg", s),
            ("--v4-gdsii", "x" * 33, "--v4-gdsii-out", g),
            ("--v4-gdsii-out", g, "--v4-gdsii-svg", g),
            ("--v4-gdsii-out", g, "--out", g),
            ("--v4-gdsii-svg", s, "--out", s),
            ("--v4-gdsii-out", g, "--v4-gdsii-svg", work),
            ("--v4-gdsii-out", g, "--v4-gdsii-svg", Path(work) / "missing" / "mask.svg"),
            ("--v4-gdsii-out", g, "--v4-gdsii-out", s),
            ("--v4-gdsii-svg", "--v4-gdsii-out", g),
            ("--v4-gdsii-out",),
        ]
        if os.name == "nt":
            negative.append(("--v4-gdsii-out", g, "--v4-gdsii-svg", g.with_name("DEFAULT.GDS")))
        for args in negative:
            cp = subprocess.run([CLI, *args], cwd=work, capture_output=True)
            require(cp.returncode in (1, 2) and (g.read_bytes(), s.read_bytes()) == original,
                    f"bad argument accepted or originals corrupted: {args}")

    klayout = "not run: klayout.db unavailable"
    try:
        import klayout.db as db
    except ModuleNotFoundError as exc:
        if exc.name not in ("klayout", "klayout.db"):
            raise
    else:
        layout = db.Layout()
        layout.read(str(binary))
        top = layout.top_cell()
        require(top.name == cell and math.isclose(layout.dbu, 0.001), "KLayout top cell or units")
        independent = []
        for index in layout.layer_indexes():
            info = layout.get_info(index)
            for shape in top.shapes(index).each():
                bound = shape.bbox()
                require(shape.is_box() or (shape.is_polygon() and shape.polygon.area() == bound.area()),
                        "KLayout nonrectangular boundary")
                independent.append((info.layer, info.datatype, bound.left, bound.bottom, bound.right, bound.top))
        require(sorted(independent) == sorted(boxes), "KLayout geometry differs")
        klayout = "pass"
    return {"cell": cell, "dbu_nm": 1, "boundaries": len(boxes), "layers": sorted({r[0] for r in boxes}),
            "gds_bytes": len(raw), "svg_bytes": svg.stat().st_size, "klayout": klayout,
            "same_geometry": True, "negative_cases": len(negative),
            "sha256": {str(f): hashlib.sha256(f.read_bytes()).hexdigest() for f in (binary, svg, report)}}


def cad_export_paths():
    """Prove preflight fails before touching an existing STEP, STL or JSON."""
    from pathlib import Path

    with tempfile.TemporaryDirectory() as work:
        base = Path(work)
        step, stl, report = (base / ("diseño." + ext) for ext in ("step", "stl", "json"))
        args = [CLI, "--v4-cad", "enclosure"]
        subprocess.run([*args, "--cad-step-out", step.name, "--cad-stl-out", stl,
                        "--out", report.name], cwd=base, capture_output=True, check=True)
        meta = json.loads(report.read_text("utf-8"))
        if not (meta["ok"] and step.read_bytes().startswith(b"ISO-10303-21;") and
                meta["stepBytes"] == step.stat().st_size and meta["stlBytes"] == stl.stat().st_size):
            raise AssertionError("CAD: distinct absolute/relative Unicode destinations failed")
        original = {p: p.read_bytes() for p in (step, stl, report)}
        cases = [
            ("--cad-step-out", step.name, "--out", step),
            ("--cad-stl-out", stl, "--out", stl.name),
            ("--cad-step-out", step, "--cad-stl-out", "." + os.sep + step.name),
            ("--cad-step-out", step, "--cad-stl-out", base),
            ("--cad-step-out", step, "--out", base / "missing" / "report.json"),
            ("--cad-step-out", step, "--cad-step-out", report),
            ("--cad-stl-out", "--out", report),
            ("--cad-step-out", step, "--v4-gdsii-svg", stl),
        ]
        if os.name == "nt":
            cases.extend([("--cad-step-out", step, "--cad-stl-out", step.name.upper()),
                          ("--cad-step-out", step, "--out", step.name + "."),
                          ("--cad-step-out", "New.step", "--out", "new.STEP")])
        try:
            os.link(step, base / "alias.step")
        except OSError:
            pass  # Some temporary volumes lack hard links.
        else:
            cases.append(("--cad-step-out", step, "--out", "alias.step"))
        for case in cases:
            cp = subprocess.run([*args, *case], cwd=base, capture_output=True)
            if cp.returncode != 2 or any(p.read_bytes() != content for p, content in original.items()):
                raise AssertionError(f"CAD: bad destination accepted or previous files changed: {case}")
        return len(cases)


def galvanometer_and_pot_tracks():
    """Puente cargado y P9 desde la CLI, con oráculos externos a la matriz MNA."""
    import math
    from pathlib import Path

    def require(condition, reason):
        if not condition:
            raise AssertionError(reason)

    def near(got, want, reason, tol=2e-9):
        require(math.isclose(got, want, rel_tol=2e-7, abs_tol=tol),
                f"{reason}: {got!r} != {want!r}")

    def rows(cir, identifier):
        return [line.split() for line in cir.lower().splitlines()
                if line.startswith(identifier + " ")]

    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp) / "medición µA"
        folder.mkdir()
        state_path = folder / "puente.json"
        cir_path = folder / "puente.cir"
        report_path = folder / "resultado.json"
        meter_arg = "--v4-galvanometer"
        meter_spec = "RG:1000:100e-6"

        def sample(st, *args):
            state_path.write_text(json.dumps(st), encoding="utf-8")
            run_cli("--state-in", str(state_path), "--export-spice", str(cir_path),
                    "--out", str(report_path), *args)
            report = json.loads(report_path.read_text(encoding="utf-8"))
            require(report["ok"], report["warnings"])
            return report, cir_path.read_text(encoding="utf-8")

        def rejected(*args):
            cp = subprocess.run([CLI, *args, "--out", "-"], cwd=folder, capture_output=True)
            require(cp.returncode == 2 and not cp.stdout, f"debió rechazar {args}: {cp}")

        # El puente ordinario sigue siendo RG=10 kΩ, no un instrumento implícito.
        legacy = json.loads(run_cli("--preset", "2", "--probe", "off", "--out", "-"))
        require(legacy["galvanometers"] == [], "el preset no debe inventar un instrumento")
        balanced = json.loads(run_cli("--preset", "2", "--probe", "off", meter_arg, meter_spec,
                                      "--state-out", str(state_path), "--out", "-"))
        g, = balanced["galvanometers"]
        require(g["status"] == "ok" and g["readable"] and not g["overrange"], g)
        near(g["current_a"], 0.0, "puente equilibrado", 1e-10)
        state = json.loads(state_path.read_text(encoding="utf-8"))
        parts = {c["id"]: c for c in state["comps"]}
        coil = parts["RG"]
        require(coil["subtype"] == "GALVANOMETER" and coil["kind"] == "R" and
                coil["actual"] == 1000 and coil["param2"] == 1e-4 and len(parts) == 5,
                "la bobina reemplaza una sola rama y conserva escala en µA")
        parts["R4"].update(actual=1200, nominal=1200)

        # Thévenin de ambos divisores, GDM en paralelo y los 50 mΩ de la GPE.
        x, y = 2000 / 3000, 1200 / 1700
        ra, rb = 1000 * x, 500 * y
        def bridge_current(rg, rin=1e7):
            rl = 1 / (1 / rg + 1 / rin)
            i_ab = (x - y) / (ra + rb + rl)
            supply_g = (1 - x + ra * i_ab) / 1000 + (1 - y - rb * i_ab) / 500
            return (10 / (1 + 0.05 * supply_g)) * i_ab * rl / rg

        expected = bridge_current(1000)
        report, deck = sample(state)
        g, = report["galvanometers"]
        near(g["current_a"], expected, "corriente con carga")
        near(g["voltage_v"], expected * 1000, "tensión A-B")
        near(g["power_w"], expected ** 2 * 1000, "potencia de bobina")
        near(g["fraction"], expected / 1e-4, "fracción física no recortada")
        require(g["needle"] == -1 and g["overrange"] and g["status"] == "overrange", g)
        require(len(rows(deck, "r_rg")) == 1 and float(rows(deck, "r_rg")[0][3]) == 1000,
                "bobina única en SPICE")
        require(len(rows(deck, "r_dmm_rin")) == 1 and
                float(rows(deck, "r_dmm_rin")[0][3]) == 1e7, "carga DCV en SPICE")

        cross, _ = sample(state, "--solver", "crosscheck")
        solver = cross["solver"]
        if solver["ngspice_available"]:
            require(solver["crosscheck_ran"] and not solver["fallback_used"], solver)
            near(cross["galvanometers"][0]["current_a"], expected, "ngspice: corriente CC")
        else:
            require(solver["fallback_used"] and solver["active"] == "mna", solver)
        coil["a"], coil["b"] = coil["b"], coil["a"]
        reverse, _ = sample(state)
        g, = reverse["galvanometers"]
        near(g["current_a"], -expected, "invertir las puntas")
        require(g["needle"] == 1 and g["overrange"], g)
        smooth, _ = sample(state, meter_arg, "RG:10000:1e-3")
        g, = smooth["galvanometers"]
        near(g["needle"], -bridge_current(10000) / 1e-3, "cambiar carga y escala")
        require(not g["overrange"] and g["status"] == "ok", g)
        coil["pin_a_disc"] = True
        opened, deck = sample(state)
        g, = opened["galvanometers"]
        require(g["status"] == "open" and not g["readable"] and g["needle"] is None and
                not rows(deck, "r_rg"), "una patilla suelta no es un cero equilibrado")
        coil.update(pin_a_disc=False, failure="burned")
        failed, deck = sample(state)
        require(failed["galvanometers"][0]["status"] == "failed" and not rows(deck, "r_rg"),
                "la bobina averiada no se reconecta sola")
        coil["failure"] = ""
        state["wires"].append({"id": "W5", "a": coil["a"], "b": coil["b"]})
        shorted, _ = sample(state)
        require(shorted["galvanometers"][0]["status"] == "shorted", "ambas puntas en un nodo")
        state["wires"].pop()
        for invalid in ("RG:0:1e-4", "RG:-1:1e-4", "RG:1:0", "RG:1:-1", "RG:nan:1",
                        "RG:1:inf", "RG:1000:1e-4:", "ZZ:1:1", "RG:1:100uA", ""):
            rejected("--preset", "2", meter_arg, invalid)
        rejected("--preset", "2", meter_arg, meter_spec, meter_arg, meter_spec)
        rejected("--preset", "1", meter_arg, "C1:10:1")
        coil["param2"] = 0
        state_path.write_text(json.dumps(state), encoding="utf-8")
        rejected("--state-in", str(state_path))

        # VR genérico sin carga y equivalente P9: pista de 1 kΩ con 100 Ω
        # de cursor a B. 0 = cursor en A; 1 = en B. Alimentación de 1 V.
        state["psu"].update(voltage=1, ch2_on=False)
        state["dmm"].update(probe_r="", probe_b="")
        state["wires"] = [{"id": "W1", "a": "PSU_POS", "b": "H:0:1"},
                          {"id": "W2", "a": "PSU_NEG", "b": "H:0:21"}]
        vr = {"id": "VR", "kind": "POT", "nominal": 1000, "a": "H:4:1",
              "b": "H:4:21", "c": "H:4:11"}
        load = {"id": "RL", "kind": "R", "nominal": 100, "a": "H:2:11", "b": "H:2:21",
                "subtype": "GALVANOMETER", "param2": 0.02}
        samples = []
        for pos in (0, 0.005, 0.25, 0.5, 0.995, 1):
            vr["pot_pos"] = pos
            state["comps"] = [vr]
            generic, deck = sample(state)
            aw = min(999.999, max(0.001, pos * 1000))
            wb = 1000 - aw
            near(float(rows(deck, "r_vr_a")[0][3]), aw, "tramo A-W")
            near(float(rows(deck, "r_vr_b")[0][3]), wb, "tramo W-B")
            near(generic["diagnostics"][0]["i"], 1 / 1000.05, "VR sin carga", 5.1e-7)
            state["comps"] = [vr, load]
            loaded, _ = sample(state)
            equiv = aw + 100 * wb / (100 + wb)
            amps = 1 / (equiv + 0.05)
            iload = amps * wb / (100 + wb)
            actual = loaded["galvanometers"][0]["current_a"]
            near(actual, iload, "corriente de carga del cursor", 1e-10)
            near(loaded["diagnostics"][0]["power_w"],
                 amps ** 2 * aw + (amps - iload) ** 2 * wb, "potencia de ambas pistas", 5.1e-6)
            samples.append({"cursor": pos, "equivalent_ohm": equiv, "measured_load_a": actual})
        return {"bridge_expected_a": expected, "bridge_actual_a": report["galvanometers"][0]["current_a"],
                "ngspice": solver["active"] if solver["crosscheck_ran"] else None,
                "potentiometer": samples}


def pds_neutral_reports(td, check):
    # Own, inert PDS container: one declared missing dependency and
    # uninterpreted members, no commercial application/corpus required.
    pds_dir = FsPath(td) / "pds_neutral"
    pds_dir.mkdir()
    pds = pds_dir / "Parcial.PDSPRJ"
    with ZipFile(pds, "w") as z:
        z.writestr("PROJECT.XML", b'<PROJECT><TIMESTAMP RELEASE="813" FILEVER="830"/>'
                                 b'<SCRIPTS><STRING>EXTERNAL.DAT</STRING></SCRIPTS></PROJECT>')
        z.writestr("LIBS/A/OPAQUE.LIB", b"fixture\x00\xff")
        z.writestr("LIBS/B/OPAQUE.LIB", b"fixture\x00\xff")
    original = pds.read_bytes()
    sentinel = pds_dir / "existente.json"
    sentinel.write_bytes(b"existing-data-sentinel")
    native_destination = pds_dir / "nuevo.pdsprj"

    def local_pds(command, *opts):
        return subprocess.run([CLI, command, str(pds), *map(str, opts)], cwd=pds_dir,
                              capture_output=True, text=True, encoding="utf-8", timeout=15)

    for command in ("--v3-inspect", "--v3-roundtrip", "--import-file"):
        cp = local_pds(command)
        payload = json.loads(cp.stdout) if cp.returncode == 0 else {}
        check(payload.get("exportScope") == "neutral-json-only"
              and payload.get("projectIntegralReady") is False and payload.get("nativeProteusExported") is False
              and payload.get("requiresOriginal") is True,
              f"Proteus {command}: salida parcial neutral y original requerido")
        for target, expected_rc in ((pds, 2), (native_destination, 2), (sentinel, 1)):
            refused = local_pds(command, "--out", target)
            check(refused.returncode == expected_rc and ".json" in refused.stderr
                  and pds.read_bytes() == original
                  and sentinel.read_bytes() == b"existing-data-sentinel" and not native_destination.exists(),
                  f"Proteus {command}: no sobrescribe ni genera destino nativo")

    neutral = pds_dir / "nuevo.JSON"
    exported = local_pds("--v3-roundtrip", "--out", neutral)
    data = json.loads(neutral.read_bytes()) if exported.returncode == 0 and neutral.is_file() else {}
    check(data.get("ok") is True and data.get("losslessStructure") is True
          and data.get("analysisScope") == "container-only"
          and data.get("unresolvedDeclaredDependencies") == 1
          and data.get("opaqueOrUnverifiedMembers") == 2 and data.get("dependenciesAfter") == 1
          and data.get("originalFormatRewritten") is False and pds.read_bytes() == original
          and data.get("sourceSha256") == hashlib.sha256(original).hexdigest()
          and not (pds_dir / "lab_result.json").exists(),
          "Proteus: JSON nuevo conserva estado parcial sin reescribir proyecto")
    neutral_original = neutral.read_bytes() if neutral.is_file() else b""
    denied_twice = local_pds("--v3-roundtrip", "--out", neutral)
    check(denied_twice.returncode == 1 and neutral.is_file() and neutral.read_bytes() == neutral_original,
          "Proteus: destino de informe ya existente no se trunca")


def main():
    if not os.path.exists(CLI):
        raise SystemExit(f"Falta {CLI}")
    if sys.argv[1:] == ["--rv32f"]:
        print(json.dumps(rv32f_differential(), sort_keys=True))
        return 0
    if sys.argv[1:] == ["--galvanometer"]:
        print(json.dumps(galvanometer_and_pot_tracks(), sort_keys=True))
        return 0
    if len(sys.argv) == 3 and sys.argv[1] == "--verify-gdsii":
        print(json.dumps(gdsii_roundtrip(sys.argv[2]), sort_keys=True))
        return 0
    fails = 0
    def check(cond, msg):
        nonlocal fails
        if not cond:
            print("FAIL:", msg)
            fails += 1
        else:
            print("OK  :", msg)

    check(bool(galvanometer_and_pot_tracks()), "Galvanómetro, puente cargado, VR y cursor P9")
    with tempfile.TemporaryDirectory() as td:
        def out_path(name): return os.path.join(td, name)

        # 1. H01: Separación estricta node_mid_v vs scope input (off/bnc/1x/10x)
        # Con sonda off: osciloscopio desconectado (0 V entrada/pantalla), nodo circuito 5.0 V (y 10.0 V a PSU=20V)
        oj10 = out_path("p0_off_10.json")
        run_cli("--preset", "0", "--probe", "off", "--dmm-probes", "off", "--psu-v", "10", "--out", oj10)
        d10 = json.loads(open(oj10, encoding="utf-8").read())
        check(abs(d10["circuit"]["node_mid_v"] - 5.0) < 1e-4 and d10["scope"]["ch1_connected"] is False and abs(d10["scope"]["ch1_input_dc"]) < 1e-9 and abs(d10["scope"]["ch1_dc"]) < 1e-9,
              f"H01 probe=off @10V: node={d10['circuit']['node_mid_v']:.6f}V, scope_in={d10['scope']['ch1_input_dc']:.6f}V (conn={d10['scope']['ch1_connected']})")

        oj20 = out_path("p0_off_20.json")
        run_cli("--preset", "0", "--probe", "off", "--dmm-probes", "off", "--psu-v", "20", "--out", oj20)
        d20 = json.loads(open(oj20, encoding="utf-8").read())
        check(abs(d20["circuit"]["node_mid_v"] - 10.0) < 1e-4 and d20["scope"]["ch1_connected"] is False and abs(d20["scope"]["ch1_dc"]) < 1e-9,
              f"H01 probe=off @20V: node={d20['circuit']['node_mid_v']:.6f}V, scope_in={d20['scope']['ch1_input_dc']:.6f}V")

        for pr, exp in (("bnc", 10.0 / 3.0), ("1x", 10.0 / 3.0), ("10x", 10.0 * (10.0/11.0) / (1.0 + 10.0/11.0))):
            oj = out_path(f"p0_{pr}.json")
            run_cli("--preset", "0", "--probe", pr, "--dmm-probes", "off", "--out", oj)
            d = json.loads(open(oj, encoding="utf-8").read())
            got = d["scope"]["ch1_dc"]
            check(d["scope"]["ch1_connected"] is True and abs(got - exp) < 1e-4, f"preset0 probe={pr} dmm=off: {got:.6f}V ~ {exp:.6f}V")

        # 2. Preset 0 con DMM conectado (10 MOhm carga paralela adicional!) + sonda 1x (1 MOhm)
        # Req = 1M || 1M || 10M = 10/21 MOhm -> V = 10 * (10/21)/(1 + 10/21) = 100/31 = 3.225806 V
        oj = out_path("p0_both.json")
        run_cli("--preset", "0", "--probe", "1x", "--dmm-probes", "on", "--out", oj)
        d = json.loads(open(oj, encoding="utf-8").read())
        check(abs(d["scope"]["ch1_dc"] - (100.0 / 31.0)) < 1e-4,
              f"preset0 probe=1x dmm=on (carga combinada): {d['scope']['ch1_dc']:.6f}V ~ 3.225806V")

        # 3. Screen 10x NO cambia carga física (a vdiv1=10V/div el ADC no satura y lee ~33.33 V mientras entrada queda en 3.333332 V)
        oj = out_path("p0_scr10.json")
        run_cli("--preset", "0", "--probe", "1x", "--screen-attn", "10", "--vdiv1", "10", "--dmm-probes", "off", "--out", oj)
        d = json.loads(open(oj, encoding="utf-8").read())
        check(abs(d["scope"]["ch1_dc"] - 10.0/3.0) < 1e-4 and abs(d["scope"]["ch1_displayed_dc"] - 100.0/3.0) < 1e-3 and abs(d["scope"]["ch1_mean"] - 100.0/3.0) < 0.5,
              f"screen_attn=10 multiplica lectura ({d['scope']['ch1_mean']:.4f}V) sin cambiar carga ({d['scope']['ch1_dc']:.6f}V)")

        # 4. Presets 1..4 corren limpios y generan diagnósticos coherentes
        for pid in (1, 2, 3, 4):
            oj = out_path(f"p{pid}.json")
            sj = out_path(f"s{pid}.json")
            run_cli("--preset", str(pid), "--out", oj, "--state-out", sj)
            d = json.loads(open(oj, encoding="utf-8").read())
            check(d["ok"] is True and len(d["scope"]["ch1_trace"]) > 10, f"preset {pid} ok + traza válida")
            # Roundtrip --state-in
            oj2 = out_path(f"p{pid}_rt.json")
            run_cli("--state-in", sj, "--out", oj2)
            d2 = json.loads(open(oj2, encoding="utf-8").read())
            check(abs(d2["scope"]["ch1_dc"] - d["scope"]["ch1_dc"]) < 1e-6, f"preset {pid} roundtrip JSON idéntico")

        # 5. Modo DCI (shunt real GDM-8341) en preset 4 (10 V, limite 100 mA, RL=10 Ohm)
        oj3 = out_path("p4_dci.json")
        run_cli("--preset", "4", "--dmm-mode", "DCI", "--out", oj3)
        d3 = json.loads(open(oj3, encoding="utf-8").read())
        check("A" in d3["dmm"]["unit"] or "mA" in d3["dmm"]["unit"], f"preset 4 DMM en corriente ({d3['dmm']['formatted']} {d3['dmm']['unit']})")

        # 6. H05: GPE-2323 dual canal (Independent, Series=20V, Parallel CV/CC)
        # Full-scale display does not imply a nominal 3.2 A setpoint (manual pp.45-46).
        ocap, scap = out_path("gpe_cap.json"), out_path("gpe_cap_state.json")
        run_cli("--preset", "0", "--psu-i", "3.2", "--psu-ch2-i", "3.01",
                "--out", ocap, "--state-out", scap)
        with open(ocap, encoding="utf-8") as fp: capped=json.load(fp)["psu"]
        with open(scap, encoding="utf-8") as fp: saved=json.load(fp)["psu"]
        check(capped["set_ilim"] == capped["ch2_set_ilim"] == saved["ilimit"] == saved["ch2_ilimit"] == 3.
              and capped["tec_unit_confirmed"] is False, "GPE-2323 3 A/channel: CLI and export")
        st_ind = {
            "preset_id": 0, "op_mode": 1,
            "psu": {"on": True, "ch1_on": True, "ch2_on": True, "mode": 0, "voltage": 10.0, "ilimit": 0.5, "ch2_voltage": 5.0, "ch2_ilimit": 0.5},
            "gen": {"on": False, "wave": "sine", "freq": 1000, "vpp": 5, "offset": 0, "phase": 0, "duty": 0.5, "load50": False},
            "scope": {"probe1": "off"}, "dmm": {"probe_r": "", "probe_b": ""},
            "comps": [
                {"id": "R1", "kind": "R", "a": "H:4:1", "b": "H:4:11", "nominal": 100.0, "actual": 100.0},
                {"id": "R2", "kind": "R", "a": "H:9:1", "b": "H:9:11", "nominal": 100.0, "actual": 100.0},
            ],
            "wires": [
                {"id": "W1", "a": "PSU_CH1_POS", "b": "H:0:1", "color": 0},
                {"id": "W2", "a": "PSU_CH1_NEG", "b": "H:0:11", "color": 1},
                {"id": "W3", "a": "PSU_CH2_POS", "b": "H:5:1", "color": 2},
                {"id": "W4", "a": "PSU_CH2_NEG", "b": "H:5:11", "color": 3},
            ],
        }
        s_ind_p = out_path("gpe_indep_in.json")
        o_ind_p = out_path("gpe_indep_out.json")
        open(s_ind_p, "w", encoding="utf-8").write(json.dumps(st_ind))
        run_cli("--state-in", s_ind_p, "--out", o_ind_p)
        gi = json.loads(open(o_ind_p, encoding="utf-8").read())["psu"]
        check(gi["provisional"] is False and abs(gi["vout"] - 10.0) < 0.02 and abs(gi["ch2_vout"] - 5.0) < 0.02,
              f"H05 GPE indep: CH1={gi['vout']:.3f}V CH2={gi['ch2_vout']:.3f}V")

        st_ser = dict(st_ind)
        st_ser["psu"] = {"on": True, "ch1_on": True, "ch2_on": True, "mode": 1, "voltage": 10.0, "ilimit": 0.5, "ch2_voltage": 10.0, "ch2_ilimit": 0.5}
        st_ser["comps"] = [{"id": "RL", "kind": "R", "a": "H:4:1", "b": "H:4:11", "nominal": 1000.0, "actual": 1000.0}]
        st_ser["wires"] = [
            {"id": "W1", "a": "PSU_CH1_POS", "b": "H:0:1", "color": 0},
            {"id": "W2", "a": "PSU_CH2_NEG", "b": "H:0:11", "color": 1},
        ]
        s_ser_p, o_ser_p = out_path("gpe_ser_in.json"), out_path("gpe_ser_out.json")
        open(s_ser_p, "w", encoding="utf-8").write(json.dumps(st_ser))
        run_cli("--state-in", s_ser_p, "--out", o_ser_p)
        gs = json.loads(open(o_ser_p, encoding="utf-8").read())["psu"]
        check(abs(gs["series_vout"] - 20.0) < 0.05, f"H05 GPE series 10V+10V = {gs['series_vout']:.4f}V")

        st_par = dict(st_ind)
        st_par["psu"] = {"on": True, "ch1_on": True, "ch2_on": True, "mode": 2, "voltage": 10.0, "ilimit": 0.5, "ch2_voltage": 10.0, "ch2_ilimit": 0.5}
        st_par["comps"] = [{"id": "RL", "kind": "R", "a": "H:4:1", "b": "H:4:11", "nominal": 12.0, "actual": 12.0}]
        st_par["wires"] = [
            {"id": "W1", "a": "PSU_CH1_POS", "b": "H:0:1", "color": 0},
            {"id": "W2", "a": "PSU_CH1_NEG", "b": "H:0:11", "color": 1},
        ]
        s_par_p, o_par_p = out_path("gpe_par_in.json"), out_path("gpe_par_out.json")
        open(s_par_p, "w", encoding="utf-8").write(json.dumps(st_par))
        run_cli("--state-in", s_par_p, "--out", o_par_p)
        gp = json.loads(open(o_par_p, encoding="utf-8").read())["psu"]
        check(gp["cc_mode"] is False and gp["vout"] > 9.9, f"H05 GPE parallel 0.83A<1A en CV: {gp['vout']:.4f}V")

        # H05: the floating centre of a single series load is not an
        # independent current loop. Check signed load readings, not LCD only.
        def gpe_loaded(state):
            net_path = out_path("gpe_loaded.cir")
            with open(s_ser_p, "w", encoding="utf-8") as f:
                json.dump(state, f)
            run_cli("--state-in", s_ser_p, "--out", o_ser_p, "--solver", "mna",
                    "--export-spice", net_path)
            with open(o_ser_p, encoding="utf-8") as f, open(net_path, encoding="utf-8") as deck:
                return json.load(f), deck.read().lower()

        for v, r, lim1, lim2, reverse in (
                (10., 10., .5, 3., False), (10., 10., .5, 1., False),
                (10., 10., 1., .5, False), (10., 10., .5, .5, True),
                (10., 100., .5, 1., False), (0., 10., .5, 3., False),
                (10., .001, .6, 2., False), (32., 10000., 3., 3., False),
                (10., 100., 0., .5, False)):
            rl = dict(st_ser["comps"][0], nominal=r, actual=r, rated_power_w=1000.)
            if reverse:
                rl["a"], rl["b"] = rl["b"], rl["a"]
            state = dict(st_ser, psu=dict(st_ser["psu"], voltage=v, ilimit=lim1, ch2_ilimit=lim2),
                         scope={"probe1": "off", "probe2": "off"}, comps=[rl])
            data, deck = gpe_loaded(state)
            ps, load = data["psu"], data["diagnostics"][0]
            cv_i = 2.*v/(r+.101)  # two 50 mOhm resistances and a 1 mOhm relay
            i = min(cv_i, max(.01, lim1), max(.01, lim2))  # current UI floor: 10 mA
            cc = i < cv_i
            half = .5*i*(r+.001)
            sign = -1 if reverse else 1
            check(data["ok"] and not load["open_branch"] and
                  ps["cc_mode"] == ps["ch2_cc_mode"] == cc and
                  abs(ps["iout"]-i) < 1e-5 and abs(ps["ch2_iout"]-i) < 1e-5 and
                  0. <= ps["vout"] <= v and 0. <= ps["ch2_vout"] <= v and
                  abs(ps["vout"]-half) < 1e-4 and abs(ps["ch2_vout"]-half) < 1e-4 and
                  abs(ps["series_vout"]-r*i) < 1e-4 and abs(load["v"]-sign*r*i) < 1e-4 and
                  abs(load["i"]-sign*i) < 1e-5 and abs(load["power_w"]-r*i*i) < 1e-4 and
                  "e_psu_ch2_v " in deck and "r_psu_relay_ser " in deck and
                  ("i_psu_ch1_v " if cc else "v_psu_ch1_v ") in deck and
                  ".print tran v(s1l)" in deck,
                  f"H05 series {v} V x2 / {r} ohm, limits {lim1}/{lim2} A, reversed={reverse}")
        # A dangling COM jumper draws nothing; bridging the relay bypasses
        # only its 1 mOhm contact. Neither creates a second clamped source.
        for endpoint, contact in (("H:0:6", .001), ("PSU_CH2_POS", 0.)):
            floating = dict(st_ser, psu=dict(st_ser["psu"], ch2_ilimit=1.),
                            scope={"probe1": "off", "probe2": "off"},
                            wires=st_ser["wires"]+[{"id": "WC", "a": "PSU_CH1_NEG", "b": endpoint}],
                            comps=[dict(st_ser["comps"][0], nominal=10., actual=10., rated_power_w=1000.)])
            data, deck = gpe_loaded(floating)
            ps = data["psu"]
            half = .25*(10.+contact)
            check(data["ok"] and ps["cc_mode"] and ps["ch2_cc_mode"] and
                  abs(ps["vout"]-half) < 1e-4 and abs(ps["ch2_vout"]-half) < 1e-4 and
                  abs(ps["iout"]-.5) < 1e-5 and abs(ps["ch2_iout"]-.5) < 1e-5 and
                  abs(data["diagnostics"][0]["v"]-5.) < 1e-4 and "e_psu_ch2_v " in deck and
                  ("r_psu_relay_ser " in deck) == bool(contact),
                  f"H05 no COM current through merged nodes: {endpoint}")
        # COM is loaded: 0.5 A on CH1 and ~0.1 A on CH2, different modes.
        split = dict(st_ser, psu=dict(st_ser["psu"], ch2_ilimit=1.),
                     scope={"probe1": "off", "probe2": "off"},
                     wires=st_ser["wires"]+[{"id": "WC", "a": "PSU_CH1_NEG", "b": "H:0:6"}],
                     comps=[dict(id="RU", kind="R", a="H:4:1", b="H:4:6", nominal=10., actual=10., rated_power_w=1000.),
                            dict(id="RD", kind="R", a="H:4:6", b="H:4:11", nominal=100., actual=100., rated_power_w=1000.)])
        data, deck = gpe_loaded(split)
        ps = data["psu"]
        check(data["ok"] and ps["cc_mode"] and not ps["ch2_cc_mode"] and
              abs(ps["vout"]-5.) < 1e-4 and abs(ps["iout"]-.5) < 1e-5 and
              abs(ps["ch2_iout"]-10./100.051) < 1e-5 and
              abs(ps["ch2_vout"]-10.*100.001/100.051) < 1e-4 and
              "v_psu_ch2_v " in deck and "i_psu_ch1_v " in deck,
              "H05 loaded COM: independent 0.5 A CC / 0.09995 A CV branches")
        # A load across CH1+..CH2- plus a real centre-tap current path.
        # When neither independent CV/CC pair is feasible, equal internal
        # EMFs imply U1/I2=(RL+Rc)/(2+Rs/Rm); I1=I2+U1/Rm. The 1 kohm
        # case makes that current difference visible at CLI precision.
        pos, mid = "PSU_CH1_POS", "PSU_CH1_NEG"
        rl = dict(st_ser["comps"][0], nominal=10., actual=10., rated_power_w=1000.)
        for tap, rm, stamp in (
                ("probe", 1e6, "r_sc1_r "), ("hidden", 1e7, "r_sc2_r "),
                ("bnc", 1e6, "r_sc1_r "), ("meter", 1e7, "r_dmm_rin "),
                ("manual_50", 11.1e6, "r_dmm_rin "), ("load", 1e3, "r_rtap "),
                ("open_sw", 1e9, "r_sw1 ")):
            for lim1, lim2 in ((.5, 1.), (1., .5)):
                st = dict(st_ser, psu=dict(st_ser["psu"], ilimit=lim1, ch2_ilimit=lim2),
                          scope={"probe1": "off", "probe2": "off"}, comps=[rl])
                if tap in ("probe", "bnc"):
                    st["scope"].update(probe1="1x" if tap=="probe" else "bnc", tip1=pos, gnd1=mid)
                elif tap == "hidden":
                    st["scope"].update(probe2="10x", tip2=pos, gnd2=mid, ch2_on=False)
                elif tap in ("meter", "manual_50"):
                    st["dmm"] = dict(mode="DCV", probe_r=pos, probe_b=mid,
                                     manual_fs=50. if tap=="manual_50" else 0.)
                elif tap == "load":
                    st["comps"].append(dict(id="RTAP", kind="R", a=pos, b=mid,
                                            nominal=rm, actual=rm, rated_power_w=10.))
                else:
                    st["comps"].append(dict(id="SW1", kind="SW", a=pos, b=mid, param2=0.))
                data, deck = gpe_loaded(st)
                ps = data["psu"]
                a = 10.001 / (2. + .05 / rm)
                b = 1. + a / rm
                i2 = min(lim1 / b, lim2)
                i1, u1, u2 = b * i2, a * i2, a * i2 * (1. + .05/rm)
                loaded = [line.split() for line in deck.splitlines() if line.startswith(stamp)]
                master = 1 if lim1 / b < lim2 else 2
                check(data["ok"] and not data["solver"]["fallback_used"] and
                      abs(ps["vout"]-u1) < 6e-5 and abs(ps["ch2_vout"]-u2) < 6e-5 and
                      abs(ps["iout"]-i1) < 6e-6 and abs(ps["ch2_iout"]-i2) < 6e-6 and
                      abs(data["diagnostics"][0]["v"]-10.*i2) < 6e-5 and
                      ps["cc_mode"] == (master == 1) and ps["ch2_cc_mode"] == (master == 2) and
                      f"i_psu_ch{master}_v " in deck and f"e_psu_ch{3-master}_v " in deck and
                      len(loaded) == 1 and abs(float(loaded[0][3])-rm) < 1e-8*rm,
                      f"H05 COM loaded by {tap}: signed load, coupled master CH{master}, deck retains shunt")
        # Initially both channels exceed their limits with a 15 ohm outer
        # load. Once one limits at 0.8 A the other can stay in CV: do not
        # force equal sharing if this independent operating point exists.
        for cc1 in (True, False):
            midtap = dict(st_ser, psu=dict(st_ser["psu"], ilimit=.8 if cc1 else 1.,
                                         ch2_ilimit=1. if cc1 else .8),
                          scope=dict(probe1="off", probe2="off"),
                          comps=[dict(rl, nominal=15., actual=15.),
                                 dict(id="RTAP", kind="R", a=pos, b=mid,
                                      nominal=1000., actual=1000., rated_power_w=10.)])
            if cc1:
                i1 = .8
                u1 = (15.051*i1 - 10.) / (1. + 15.051/1000.)
                i2 = i1 - u1/1000.
            else:
                i2 = .8
                u1 = (10. - .05*i2)/(1. + .05/1000.)
                i1 = i2 + u1/1000.
            u2 = 15.001*i2-u1
            data, deck = gpe_loaded(midtap)
            ps = data["psu"]
            check(data["ok"] and ps["cc_mode"] == cc1 and ps["ch2_cc_mode"] != cc1 and
                  abs(ps["vout"]-u1) < 6e-5 and abs(ps["ch2_vout"]-u2) < 6e-5 and
                  abs(ps["iout"]-i1) < 6e-6 and abs(ps["ch2_iout"]-i2) < 6e-6 and
                  abs(data["diagnostics"][0]["v"]-15.*i2) < 6e-5 and
                  f"i_psu_ch{1 if cc1 else 2}_v " in deck and
                  f"v_psu_ch{2 if cc1 else 1}_v " in deck,
                  f"H05 COM mixed CV/CC selected after coupled overload, cc1={cc1}")
        # A true 1 ohm measurement burden allows unequal but feasible CC/CC:
        # I1=0.2 A splits into I2=0.1 A and 0.1 A to COM. Keep both current
        # sources in the export. Opening the fuse physically removes the shunt.
        burden = dict(st_ser, psu=dict(st_ser["psu"], ilimit=.2, ch2_ilimit=.1),
                      scope=dict(probe1="off", probe2="off"), comps=[rl],
                      dmm=dict(mode="DCI", probe_r=pos, probe_b=mid, manual_fs=.5,
                               low_jack=True, fuse_open=False))
        for fuse in (False, True):
            burden["dmm"]["fuse_open"] = fuse
            data, deck = gpe_loaded(burden)
            ps = data["psu"]
            u = .50005 if fuse else .1
            check(data["ok"] and ps["cc_mode"] and ps["ch2_cc_mode"] and
                  abs(ps["vout"]-u) < 6e-5 and abs(ps["ch2_vout"]-(1.0001-u)) < 6e-5 and
                  abs(ps["iout"]-(.1 if fuse else .2)) < 6e-6 and abs(ps["ch2_iout"]-.1) < 6e-6 and
                  abs(data["diagnostics"][0]["v"]-1.) < 6e-5 and
                  ("r_dmm_burden " in deck) != fuse and ("i_psu_ch2_v " in deck) != fuse and
                  ("e_psu_ch2_v " in deck) == fuse,
                  f"H05 independent CC/CC or fuse-open series tracking, fuse_open={fuse}")
        # A hidden trace is still a BNC connection. Two clips on COM and
        # CH2- add a 0.1 ohm path; both tips and both shunts remain present.
        common = dict(st_ser, psu=dict(st_ser["psu"], ilimit=.5, ch2_ilimit=1.),
                      scope=dict(probe1="1x", probe2="10x", tip1=pos, gnd1=mid,
                                 tip2=pos, gnd2="PSU_CH2_NEG", ch2_on=False), comps=[rl])
        data, deck = gpe_loaded(common)
        ps = data["psu"]
        go, gu, gd = .1 + 1e-7, 1e-6, 10.
        det = go * (gu + gd) + gu * gd
        u = (.5 * (go + gd) - go) / det
        w = (go + gu - .5 * go) / det
        check(data["ok"] and ps["cc_mode"] and ps["ch2_cc_mode"] and
              abs(ps["vout"]-u) < 6e-5 and abs(ps["ch2_vout"]-(w+.001)) < 6e-5 and
              abs(ps["iout"]-.5) < 6e-6 and abs(ps["ch2_iout"]-1.) < 6e-6 and
              abs(data["diagnostics"][0]["v"]-(u+w)) < 6e-5 and
              all(name in deck for name in ("r_scope_ground_link ", "r_sc1_r ", "r_sc2_r ")),
              "H05 shared clips: the second return is present even with the trace off")
        par_cc = dict(st_par, scope={"probe1": "off", "probe2": "off"},
                      comps=[dict(st_par["comps"][0], nominal=2., actual=2., rated_power_w=1000.)])
        data, deck = gpe_loaded(par_cc)
        ps = data["psu"]
        check(ps["cc_mode"] and ps["ch2_cc_mode"] and abs(ps["iout"]+ps["ch2_iout"]-1.) < 1e-5 and
              abs(ps["vout"]-2.) < 1e-4 and abs(ps["ch2_vout"]-2.001) < 1e-4 and
              "r_psu_relay_par_p " in deck and "r_psu_relay_par_n " in deck,
              "H05 parallel 0.5 A + 0.5 A with both contacts")

        # 7. H07: GDS-1202B trigger real y detección de aliasing/Nyquist
        oj_tr = out_path("p3_trig.json")
        run_cli("--preset", "3", "--trig", "1.5", "--trig-slope", "0", "--out", oj_tr)
        dt1 = json.loads(open(oj_tr, encoding="utf-8").read())["scope"]
        check(dt1["triggered"] is True and dt1["record_length"] >= 400 and dt1["sample_rate_hz"] > 1000,
              f"H07 trigger flanco OK (pts={dt1['record_length']} fs={dt1['sample_rate_hz']:.1f}Hz)")
        oj_nt = out_path("p3_notrig.json")
        run_cli("--preset", "3", "--trig", "20.0", "--out", oj_nt)
        dt2 = json.loads(open(oj_nt, encoding="utf-8").read())["scope"]
        check(dt2["triggered"] is False, "H07 trigger fuera de rango marca triggered=false")
        oj_al = out_path("p3_alias.json")
        run_cli("--preset", "3", "--freq", "500000", "--sdiv", "0.001", "--out", oj_al)
        da = json.loads(open(oj_al, encoding="utf-8").read())["scope"]
        check(da["aliased"] is True, f"H07 aliasing detectado (f=500kHz vs nyquist={da['nyquist_hz']:.1f}Hz)")

        # 8. Suite TEC (9 áreas, AC sweep, Control TRMS, DSP AM-DSB-SC, EM Smith, RISC-V, PV, ADS1115)
        areas_j = json.loads(run_cli("--tec-areas"))
        check(len(areas_j.get("areas", [])) == 9, f"CLI --tec-areas devuelve {len(areas_j.get('areas', []))}/9 areas")
        practs_j = json.loads(run_cli("--tec-practices"))
        check(practs_j.get("count", 0) >= 40, f"CLI --tec-practices expone {practs_j.get('count', 0)} practicas")
        sw_j = json.loads(run_cli("--tec-software"))
        check(len(sw_j.get("software", [])) >= 6, "CLI --tec-software matriz 08 Software OK")
        with tempfile.TemporaryDirectory(prefix="tec-recursos-cli-") as resources_dir:
            from pathlib import Path
            root_library = Path(resources_dir, "Biblioteca sintética")
            marker = "archivo_prueba_2026012345"
            for course_n in ("I", "II"):
                folder = root_library / "04 Señales y Comunicaciones" / ("Comunicaciones Eléctricas " + course_n)
                folder.mkdir(parents=True)
                for extension in (".ms14", ".pdf"):
                    (folder / (marker + extension)).write_bytes(b"muestra")
            resource_env = dict(os.environ, LAB_TEC_RESOURCES_DIR=str(root_library))

            def resources_cli(*opts):
                cp = subprocess.run([CLI, "--tec-resources", "--area", "04", *opts],
                                    cwd=resources_dir, env=resource_env, capture_output=True, timeout=15, check=True)
                return json.loads(cp.stdout)

            filtered = resources_cli("--tec-course", "CE-I", "--tec-ext", "MS14", "--tec-query", marker, "--tec-limit", "1")
            entry = next(iter(filtered.get("entries", [])), {})
            alias = entry.get("name", "")
            course_alias = entry.get("curso", "")
            hidden = filtered.get("summary", {})
            check(filtered.get("count") == 1 and alias.startswith("recurso-") and alias.endswith(".ms14")
                  and entry.get("rutaNfc") == alias and course_alias.startswith("recurso-")
                  and hidden.get("available") is True and hidden.get("localFileCount") == 4
                  and hidden.get("driveRootPath") == hidden.get("copyRootPath") == ""
                  and marker not in json.dumps(filtered)
                  and resources_cli("--tec-course", course_alias, "--tec-query", alias).get("count") == 1
                  and resources_cli("--tec-course", "CE-II", "--tec-query", alias).get("count") == 0,
                  "CLI recursos: filtros, alias reutilizable, conteos y privacidad del índice")
        ac_j = json.loads(run_cli("--preset", "10", "--ac-sweep"))
        check(ac_j.get("ok") is True and ac_j.get("pointCount", 0) >= 40, "CLI --ac-sweep sobre RC Lab 8 OK")
        ctrl_j = json.loads(run_cli("--control-plant", "trms_33942", "--control-mode", "pid"))
        check(ctrl_j.get("ok") is True and ctrl_j["stepInfo"]["stable"] is True, "CLI --control-plant trms_33942 PID estable")
        dsp_j = json.loads(run_cli("--dsp-mode", "am_dsb_sc"))
        check(dsp_j.get("ok") is True and dsp_j.get("recoveryCorrelation", 0.0) > 0.98, "CLI --dsp-mode am_dsb_sc OK")
        tec_dsb = json.loads(run_cli("--dsp-mode", "am_dsb_sc_tec"))
        check(tec_dsb.get("ok") and tec_dsb["lpfCutoffHz"] == 75 and dsp_j.get("lpfCutoffHz") == 150
              and tec_dsb["demodulated"] != dsp_j["demodulated"], "CLI DSB-SC: fir1 literal TEC y corte de 150 Hz")
        fft_j = json.loads(run_cli("--dsp-mode", "fft"))
        check(fft_j.get("ok") and all(len(fft_j[k]) == fft_j["fftSize"] // 2 + 1
              for k in ("freqHz", "magLinear", "magDb", "psdLinearHz", "psdDbHz")),
              "CLI FFT y PSD: misma malla en ambas escalas")
        for mod in ("ask", "fsk", "bpsk", "qpsk"):
            rx = json.loads(run_cli("--dsp-mode", mod))
            check(rx.get("ok") and len(rx["eyeTraces"]) == 24 and len(rx["eyeTime"]) == 33
                  and all(len(trace) == 33 for trace in rx["eyeTraces"])
                  and len(rx["berCurveSim"]) == len(rx["ebN0CurveDb"]) == len(rx["berCurveTheory"]) == 9,
                  f"CLI {mod}: ojo y BER")
        for kind in ("butterworth", "chebyshev1", "notch"):
            pair = json.loads(run_cli("--dsp-mode", kind))
            check(pair.get("ok") and pair["mode"] == kind and pair["analog"]["domain"] == "s"
                  and pair["digital"]["domain"] == "z^-1" and len(pair["freqHz"]) == 501
                  and all(len(pair[b][v]) == 501 for b in ("analog", "digital") for v in ("magDb", "phaseDeg")),
                  f"CLI {kind}: H(s) y H(z)")
        em_j = json.loads(run_cli("--em-smith"))
        check(em_j.get("ok") is True and em_j.get("vswr", 0.0) > 1.0, "CLI --em-smith Carta de Smith OK")
        matched = json.loads(run_cli("--em-smith-spec", "50:50:0:0:3e8:1:0:0"))
        check(matched["ok"] and matched["mode"] == "smith" and matched["lengthM"] == 0
              and matched["gammaIn"] == {"re": 0, "im": 0} and matched["zIn"] == {"re": 50, "im": 0}
              and matched["vswr"] == 1 and "singleStub" not in matched and "quarterWave" not in matched,
              "CLI Smith: carga adaptada y longitud cero, sin diseno no pedido")
        lossless = json.loads(run_cli("--em-smith-spec", "50:100:0:.5:149896229:1:0:0"))
        lossy = json.loads(run_cli("--em-smith-spec", "50:100:0:.5:149896229:1:.4:0"))
        check(lossless["zIn"]["re"] == 25 and lossy["alphaNpM"] == .4
              and abs(lossy["gammaIn"]["re"] + .2234400153452131) < 2e-8
              and abs(lossy["zIn"]["re"] - 31.736741275201304) < 1e-6
              and abs(lossy["zIn"]["im"]) < 1e-8, "CLI Smith: perdida real atenúa Γ en el mismo puerto")
        reactive = json.loads(run_cli("--em-smith-spec", "50:50:50:0:3e8:1:0:1"))
        check(reactive["singleStub"]["ok"] and "quarterWave" not in reactive
              and abs(reactive["singleStub"]["d1Lambda"] - .25) < 1e-8
              and abs(reactive["singleStub"]["d2Lambda"] - .42620819117478337) < 1e-8,
              "CLI Smith: conserva las dos ramas fisicas del stub")
        dielectric = json.loads(run_cli("--em-plane-wave", "1e9:1:4:0:63.43494882292201"))
        copper = json.loads(run_cli("--em-plane-wave", "1e6:1:1:5.8e7:0"))
        check(dielectric["ok"] and dielectric["mode"] == "plane_wave" and dielectric["sigma2"] == 0
              and dielectric["skinDepthM"] is None and abs(dielectric["fresnelPar"]["re"]) < 1e-8
              and copper["ok"] and copper["freqHz"] == 1e6 and copper["incidenceDeg"] == 0
              and copper["sigma2"] == 5.8e7 and abs(copper["skinDepthM"] - 66.0854931e-6) < 1e-8,
              "CLI onda plana: Brewster sin perdidas y profundidad pelicular a 1 MHz")
        invalid_em = [
            ("--em-smith-spec",), ("--em-smith-spec", "50:50:0:0:3e8:1:0"),
            ("--em-smith-spec", "50:50:0:0:3e8:1:0:0:"), ("--em-smith-spec", "50:50:0::3e8:1:0:0"),
            ("--em-smith-spec", "50:50:0:0:3e8Hz:1:0:0"), ("--em-smith-spec", "50:50:0:0:3e8:1:0:false"),
            ("--em-smith-spec", "0:50:0:0:3e8:1:0:0"), ("--em-smith-spec", "50:-1:0:0:3e8:1:0:0"),
            ("--em-smith-spec", "50:50:0:-1:3e8:1:0:0"), ("--em-smith-spec", "50:50:0:0:3e8:1:-.4:0"),
            ("--em-smith-spec", "50:50:0:0:3e8:0:0:0"), ("--em-smith-spec", "50:50:NaN:0:3e8:1:0:0"),
            ("--em-plane-wave", "1e9:1:4:0:90"), ("--em-plane-wave", "1e9:1:4:-1:0"),
            ("--em-plane-wave", "1e9:0:4:0:30"), ("--em-plane-wave", "0:1:4:0:30"),
            ("--em-smith", "--em-plane-wave", "1e9:1:4:0:30"),
        ]
        results = [subprocess.run([CLI, *args], capture_output=True, text=True) for args in invalid_em]
        check(all(r.returncode == 2 and not r.stdout for r in results),
              "CLI EM: rechaza entradas malformadas y no devuelve resultados de un preset por defecto")
        rv_report = rv32f_differential()
        check(rv_report["total"] == 6520 and not rv_report["mismatches"],
              f"CLI --riscv: {rv_report['total']} vectores RV32F + fflags, BHT y L1")
        rv_j = json.loads(run_cli("--riscv", "fibonacci"))
        check(rv_j.get("halted") is True and "13" in str(rv_j.get("console", "")), "CLI --riscv fibonacci -> fib(7)=13")
        venus_fib = json.loads(run_cli("--riscv-ecall-abi", "venus", "--riscv", "fibonacci"))
        check(rv_j.get("ecall_abi") == "rars" and rv_j.get("regs", {}).get("a0") == 13 and
              venus_fib.get("ecall_abi") == "venus" and venus_fib.get("console") == "13" and
              venus_fib.get("exit_code") == 0 and venus_fib.get("halted") is True and
              venus_fib.get("regs", {}).get("a1") == 13,
              "CLI RARS by default and explicit Venus both calculate fib(7) with independent ABI registers")
        venus_exit = ".text\nli a0,1\nli a1,121\necall\nli a0,17\nli a1,-23\necall\n"
        rv_venus = json.loads(run_cli("--riscv", venus_exit, "--riscv-ecall-abi", "venus"))
        check(rv_venus.get("console") == "121" and rv_venus.get("exit_code") == -23 and
              rv_venus.get("halted") is True and rv_venus.get("faulted") is False,
              "CLI Venus synthetic ecall print_int and exit2 report a1")
        for args in (("--riscv", "fibonacci", "--riscv-ecall-abi", "unknown"),
                     ("--riscv", "fibonacci", "--riscv-ecall-abi"),
                     ("--riscv-ecall-abi", "venus")):
            invalid = subprocess.run([CLI, *args], capture_output=True, text=True, timeout=15)
            check(invalid.returncode == 2 and "--riscv-ecall-abi" in invalid.stderr,
                  f"CLI rejects invalid or orphan ABI flag: {args}")
        venus_sbrk = json.loads(run_cli("--riscv-ecall-abi", "venus", "--riscv",
                                        ".text\nli a7,1\nli a0,9\nli a1,16\necall\nmv s0,a0\nli a0,10\necall\n"))
        check(venus_sbrk.get("faulted") is False and venus_sbrk.get("console") == "" and
              venus_sbrk.get("regs", {}).get("s0", 0) >= 0x10018000,
              "CLI Venus sbrk (ecall 9) allocates heap in a0 without falling through to RARS a7")
        unsupported = subprocess.run([CLI, "--riscv-ecall-abi", "venus", "--riscv",
                                      ".text\nli a7,1\nli a0,93\nli a1,16\necall\n"],
                                     capture_output=True, text=True, timeout=15)
        report = json.loads(unsupported.stdout)
        check(unsupported.returncode == 1 and report.get("faulted") is True and
              report.get("console") == "" and report.get("fault", "").startswith("ECALL Venus 93:"),
              "CLI unsupported Venus service (93) is a fault; it cannot fall through to RARS")
        pv_j = json.loads(run_cli("--pv-sweep", "--pv-irrad", "1000", "--pv-temp", "25"))
        check(pv_j.get("ok") is True and pv_j.get("pmppW", 0.0) > 30.0, f"CLI --pv-sweep Pmpp={pv_j.get('pmppW', 0):.1f}W")
        ppg_j = json.loads(run_cli("--ads1115-bpm", "72"))
        check(ppg_j.get("ok") is True and abs(ppg_j.get("estimatedBpm", 0.0) - 72.0) < 2.5, "CLI --ads1115-bpm 72 OK")

        # 9. Solvers avanzados multidominio (EM 3D FDTD, PLC IEC 61131-3, VLSI TCAD/GDSII, PLL/DDS/AD633, CAD STEP/STL, ARM Cortex-M, Caché L1/L2)
        em3d_j = json.loads(run_cli("--v4-em3d", "fdtd"))
        check(em3d_j.get("ok") is True and em3d_j.get("cflStable") is True and em3d_j.get("relErrorPct", 99.0) < 2.0,
              f"CLI --v4-em3d fdtd TE101 err={em3d_j.get('relErrorPct')}%")
        plc_j = json.loads(run_cli("--v4-plc", "motor_starter"))
        check(plc_j.get("ok") is True and plc_j.get("finalVars", {}).get("MOTOR_DELTA", 0.0) > 0.5,
              "CLI --v4-plc motor_starter Y->Delta OK")
        for cycle_ms in ("5", "10"):
            start = json.loads(run_cli("--v4-plc", "ladder_blocks", "--v4-num-scans", "1",
                                       "--v4-cycle-ms", cycle_ms))
            values = start.get("finalVars", {})
            initial = {"X": 0, "LOAD": 1, "Up.Q": 0, "Down.Q": 0, "Started.CV": 0, "Parts.CV": 2}
            check(start["ok"] and all(values.get(k) == v for k, v in initial.items()),
                  f"CLI PLC ladder_blocks: initialized inputs, no false edges, {cycle_ms} ms")
        tcad_j = json.loads(run_cli("--v4-vlsi-tcad", "wet"))
        check(tcad_j.get("ok") is True and tcad_j.get("doseConservationErrorPct", 99.0) < 0.5,
              "CLI --v4-vlsi-tcad wet Deal-Grove + Crank-Nicolson OK")
        profile = tcad_j["implantProfile"]
        check(tcad_j["peakSurfaceConcCm3"] == profile["peakConcentrationCm3"]
              and abs(profile["surfaceConcentrationCm3"] / 2.1870504695959455e18 - 1) <= .002
              and abs(profile["peakConcentrationCm3"] / 4.475698396486317e18 - 1) <= .002
              and abs(profile["peakDepthUm"] - .148872504774516) <= profile["meshPitchUm"] <= .006277,
              "TCAD wet: C(0), pico, profundidad y alias del máximo")
        gds_j = json.loads(run_cli("--v4-gdsii", "CMOS_INV_X1"))
        check(gds_j.get("ok") is True and gds_j.get("drcClean") is True and gds_j.get("lvsMatched") is True,
              "CLI --v4-gdsii CMOS_INV_X1 DRC+LVS OK")
        gds_report = gdsii_roundtrip(td)
        check(gds_report["same_geometry"] and gds_report["boundaries"] == 11,
              f"CLI GDSII/SVG: identical masks, units, cell and 11 boundaries; KLayout: {gds_report['klayout']}")
        pll_j = json.loads(run_cli("--v4-rf-ic", "pll"))
        check(pll_j.get("ok") is True and pll_j.get("locked") is True, "CLI --v4-rf-ic pll CD4046 locked OK")
        dds_j = json.loads(run_cli("--v4-rf-ic", "dds"))
        check(dds_j.get("ok") is True and dds_j.get("sfdrDbc", 0.0) > 55.0, "CLI --v4-rf-ic dds AD9833 SFDR OK")
        step_p = out_path("enclosure.step")
        stl_p = out_path("enclosure.stl")
        cad_j = json.loads(run_cli("--v4-cad", "enclosure", "--cad-step-out", step_p, "--cad-stl-out", stl_p))
        check(cad_j.get("ok") is True and cad_j.get("stepCheck", {}).get("eulerValid") is True
              and os.path.exists(step_p) and os.path.getsize(step_p) > 2000
              and os.path.exists(stl_p) and os.path.getsize(stl_p) > 2000,
              "CLI --v4-cad enclosure genera STEP AP214 (Euler valido) + STL binario OK")
        cad_invalid = cad_export_paths()
        check(cad_invalid >= 8, f"CLI STEP/STL/JSON: UTF-8 paths and {cad_invalid} invalid destinations rejected")
        # INA128: --v4-p2 is in mV; --v4-power-w is the legacy third slot (common mode in V).
        for rg, diff_mv, common_v, expected in ((500, None, 0, 1.01), (500, None, 1, 1.010101),
                                                 (500, 0, 0, 0), (500, -0.0, 0, 0),
                                                 (500, 0, 1, .000101), (500, 0, -1, -.000101),
                                                 (500, .001, 0, .000101), (500, -.001, 0, -.000101),
                                                 (1000, 0, 0, 0), (1000, None, 0, .51)):
            args = ["--v4-adv-device", "ina128", "--v4-p1", str(rg), "--v4-power-w", str(common_v)]
            if diff_mv is not None:
                args.extend(["--v4-p2", str(diff_mv)])
            ina = json.loads(run_cli(*args))
            check(ina["ok"] and ina["metrics"]["gain"] == 1 + 50000 / rg
                  and abs(ina["metrics"]["vOutV"] - expected) < 1e-12,
                  f"INA128 G(Rg={rg}), diff={diff_mv} mV, common={common_v} V")
        arm_j = json.loads(run_cli("--arm-cortex-m", "demo"))
        check(arm_j.get("halted") is True and arm_j.get("r0") == 55 and arm_j.get("uartTx") == "OK\n",
              "CLI --arm-cortex-m demo r0=55 uart='OK\\n' OK")
        mem_j = json.loads(run_cli("--mem-hierarchy", "sequential"))
        check(mem_j.get("ok") is True and mem_j.get("l1HitRatePct", 0.0) > 90.0,
              f"CLI --mem-hierarchy sequential L1={mem_j.get('l1HitRatePct')}% OK")
        help_dir = os.path.join(td, "help_check")
        os.makedirs(help_dir, exist_ok=True)
        cp_help = subprocess.run([CLI, "--help"], cwd=help_dir, capture_output=True, text=True, timeout=15)
        check(cp_help.returncode == 0 and "Uso: lab_cli" in cp_help.stdout
              and not os.path.exists(os.path.join(help_dir, "lab_result.json")),
              "CLI --help devuelve 0, imprime ayuda y no crea lab_result.json")
        cp_unk = subprocess.run([CLI, "--opcion-inexistente-xyz"], cwd=help_dir, capture_output=True, text=True, timeout=15)
        check(cp_unk.returncode == 2 and "Opcion desconocida" in cp_unk.stderr
              and not os.path.exists(os.path.join(help_dir, "lab_result.json")),
              "CLI rechaza bandera desconocida con codigo 2 y sin crear lab_result.json")

        pds_neutral_reports(td, check)

    if fails:
        print(f"RESUMEN: {fails} fallo(s)")
        return 1
    print("RESUMEN: todas las pruebas lab_cli pasaron OK")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
