#!/usr/bin/env python3
"""Cotejo independiente Verilog RTL: simulador nativo C++23 vs Icarus Verilog (iverilog/vvp).
Con --synthetic-only (después de la ruta a lab_cli) no lee ni ejecuta fuentes de Drive.
Retorna código 77 (SKIP_RETURN_CODE) si iverilog/vvp no está instalado en el entorno."""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LAB_CLI = Path(sys.argv[1]).resolve() if len(sys.argv) >= 2 else (ROOT / "build" / "lab_cli.exe")


def find_iverilog() -> tuple[Path | None, Path | None]:
    candidates = [
        Path(r"D:\DevTools\msys64\ucrt64\bin"),
        Path(r"D:\DevTools\iverilog\bin"),
        Path(r"C:\iverilog\bin"),
    ]
    iv_which = shutil.which("iverilog")
    vv_which = shutil.which("vvp")
    if iv_which and vv_which:
        return Path(iv_which), Path(vv_which)
    for d in candidates:
        iv = d / "iverilog.exe"
        vv = d / "vvp.exe"
        if iv.is_file() and vv.is_file():
            return iv, vv
    return None, None


def find_drive_copy_root() -> Path | None:
    env_dir = os.environ.get("LAB_TEC_RESOURCES_DIR")
    for base in ([Path(env_dir)] if env_dir else []) + [ROOT / "Recursos Drive TEC"]:
        if not base.is_dir():
            continue
        sub = base / "Tec San Carlos (copia parcial)"
        return sub if sub.is_dir() else base
    return None


def parse_vcd_values(vcd_text: str, max_time: int | None = None) -> tuple[dict[str, str], int]:
    id_to_name: dict[str, str] = {}
    values: dict[str, str] = {}
    in_defs = True
    cur_t = 0
    for raw in vcd_text.splitlines():
        line = raw.strip()
        if not line:
            continue
        if in_defs:
            if line.startswith("$var "):
                parts = line.split()
                if len(parts) >= 5:
                    sym = parts[3]
                    name = parts[4].split("[")[0]
                    id_to_name.setdefault(sym, name)
            elif line.startswith("$enddefinitions"):
                in_defs = False
        else:
            if line.startswith("#"):
                t = int(line[1:])
                if max_time is not None and t > max_time:
                    break
                cur_t = t
                continue
            if line.startswith("$"):
                continue
            if line[0] in ("b", "B"):
                parts = line[1:].split()
                if len(parts) == 2 and parts[1] in id_to_name:
                    val_bits = parts[0].lstrip("0") or "0"
                    values[id_to_name[parts[1]]] = val_bits
            elif line[0] in ("0", "1", "x", "X", "z", "Z") and len(line) >= 2:
                sym = line[1:].strip()
                if sym in id_to_name:
                    values[id_to_name[sym]] = line[0].lower()
    return values, cur_t


def parse_vcd_final_values(vcd_text: str) -> dict[str, str]:
    vals, _ = parse_vcd_values(vcd_text)
    return vals


def run_icarus(iv: Path, vv: Path, src_path: Path, work_dir: Path, inc_dir: Path | None = None) -> tuple[str, str]:
    vvp_out = work_dir / "sim.vvp"
    cmd = [str(iv), "-o", str(vvp_out)]
    if inc_dir:
        cmd += ["-I", str(inc_dir)]
    cmd.append(str(src_path))
    cp1 = subprocess.run(cmd, cwd=str(work_dir), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30)
    if cp1.returncode != 0:
        raise RuntimeError(f"iverilog failed on {src_path.name}: {cp1.stderr}")
    cp2 = subprocess.run([str(vv), str(vvp_out)], cwd=str(work_dir), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30)
    if cp2.returncode != 0:
        raise RuntimeError(f"vvp failed on {src_path.name}: {cp2.stderr}")
    vcd_files = sorted(work_dir.glob("*.vcd"))
    vcd_text = vcd_files[0].read_text(encoding="utf-8", errors="replace") if vcd_files else ""
    return cp2.stdout, vcd_text


def run_cli(src_path: Path, opt_in: str | None = None) -> tuple[int, dict]:
    env = os.environ.copy()
    env.pop("LAB_VERILOG_ICARUS", None)
    if opt_in is not None:
        env["LAB_VERILOG_ICARUS"] = opt_in
    cp = subprocess.run(
        [str(LAB_CLI), "--verilog", str(src_path)],
        env=env,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=30,
    )
    return cp.returncode, json.loads(cp.stdout)


def run_native_cli(src_path: Path) -> dict:
    rc, report = run_cli(src_path)
    if rc != 0 or not report.get("ok") or report.get("backend") != "native_cpp23":
        raise RuntimeError(f"No se pudo demostrar una simulación nativa independiente ({rc}): {report}")
    return report


def native_signal(nat: dict, name: str, default: int = -1) -> int:
    sigs = nat.get("signals") or nat.get("finalSignals") or {}
    if name in sigs:
        return int(sigs[name])
    for k, v in sigs.items():
        if k.endswith("." + name):
            return int(v)
    return default


def main() -> int:
    iv, vv = find_iverilog()
    if not iv or not vv:
        print("SKIP: iverilog/vvp no instalado (código 77)")
        return 77
    if not LAB_CLI.is_file():
        print(f"FAIL: falta {LAB_CLI}")
        return 1

    fails = 0

    def check(cond: bool, msg: str):
        nonlocal fails
        print(("OK  : " if cond else "FAIL: ") + msg)
        if not cond:
            fails += 1

    with tempfile.TemporaryDirectory(prefix="tec_iverilog_xcheck_") as td:
        tmp = Path(td)

        # Only this finite synthetic fixture exercises the optional process fallback.
        # The macro expands to 'module' in Icarus and is outside the native parser.
        if os.name == "nt":
            advanced = tmp / "macro_tb.v"
            advanced.write_text(
                "\x60define OPEN_MODULE module\n\x60OPEN_MODULE tb;\n"
                "  reg [3:0] known, floating; reg [64:0] wide;\n"
                "  initial begin\n"
                "    $dumpfile(\"macro.vcd\"); $dumpvars(0, tb);\n"
                "    known=4'd13; floating=4'b10xz; wide=65'h10000000000000001; #1; $finish;\n"
                "  end\nendmodule\n", encoding="utf-8",
            )
            for opt_in in (None, "0", "yes"):
                rc, report = run_cli(advanced, opt_in)
                check(rc != 0 and report.get("ok") is False and report.get("backend") == "native_cpp23",
                      f"Icarus no se invoca sin opt-in explícito ({opt_in!r})")
            rc, report = run_cli(advanced, "1")
            signals = report.get("signals", {})
            check(rc == 0 and report.get("ok") and report.get("backend") == "iverilog_vvp"
                  and signals.get("tb.known") == 13 and "tb.floating" not in signals
                  and "tb.wide" not in signals and report.get("vcd_bytes", 0) > 0
                  and any("tb.floating" in item for item in report.get("warnings", []))
                  and any("tb.wide" in item for item in report.get("warnings", [])),
                  "Icarus opt-in: backend distinto, X/Z y 65 bits no se convierten en enteros falsos")

        # 1. Synthetic 4-bit adder testbench (native vs Icarus Verilog)
        suma_v = tmp / "suma_tb.v"
        suma_v.write_text(
            "`timescale 1ns/1ps\n"
            "module suma(input [3:0] a, input [3:0] b, output [4:0] y); assign y = a + b; endmodule\n"
            "module tb;\n"
            "  reg [3:0] a, b;\n"
            "  wire [4:0] y;\n"
            "  suma dut(.a(a), .b(b), .y(y));\n"
            "  initial begin\n"
            "    $dumpfile(\"suma.vcd\"); $dumpvars(0, tb);\n"
            "    a = 4'd3; b = 4'd5; #10; $display(\"y=%0d\", y);\n"
            "    a = 4'd9; b = 4'd6; #10; $display(\"y=%0d\", y);\n"
            "    a = 4'd15; b = 4'd15; #10; $display(\"y=%0d\", y);\n"
            "    $finish;\n"
            "  end\n"
            "endmodule\n",
            encoding="utf-8",
        )
        w1 = tmp / "run_suma"
        w1.mkdir()
        iv_out, iv_vcd = run_icarus(iv, vv, suma_v, w1)
        nat = run_native_cli(suma_v)
        iv_vals = parse_vcd_final_values(iv_vcd)
        nat_y = native_signal(nat, "y")
        check(
            bool(nat.get("ok"))
            and "y=8" in iv_out and "y=15" in iv_out and "y=30" in iv_out
            and int(iv_vals.get("y", "0"), 2) == 30
            and nat_y == 30,
            f"suma 4-bit native vs Icarus: icarus_y={iv_vals.get('y')} (30) native_y={nat_y}",
        )

        # Verify lab_cli --vcd parses Icarus-generated VCD cleanly
        vcd_parse = subprocess.run(
            [str(LAB_CLI), "--vcd", str(w1 / "suma.vcd")],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=20,
        )
        vp = json.loads(vcd_parse.stdout)
        vcd_ch = int(vp.get("channelCount", len(vp.get("channels", []))))
        check(vcd_parse.returncode == 0 and bool(vp.get("ok")) and vcd_ch >= 3,
              f"lab_cli --vcd parsea VCD real de Icarus ({vcd_ch} canales)")

        # 2. Synthetic 32x32=64-bit exact multiplier (100000 * 100000 = 10000000000)
        mult_v = tmp / "mult32_tb.v"
        mult_v.write_text(
            "`timescale 1ns/1ps\n"
            "module mult32(input [31:0] a, input [31:0] b, output [63:0] p); assign p = a * b; endmodule\n"
            "module tb;\n"
            "  reg [31:0] a, b;\n"
            "  wire [63:0] p;\n"
            "  mult32 dut(.a(a), .b(b), .p(p));\n"
            "  initial begin\n"
            "    $dumpfile(\"mult32.vcd\"); $dumpvars(0, tb);\n"
            "    a = 32'd13; b = 32'd19; #10; $display(\"p=%0d\", p);\n"
            "    a = 32'd100000; b = 32'd100000; #10; $display(\"p=%0d\", p);\n"
            "    $finish;\n"
            "  end\n"
            "endmodule\n",
            encoding="utf-8",
        )
        w2 = tmp / "run_mult"
        w2.mkdir()
        iv_m_out, iv_m_vcd = run_icarus(iv, vv, mult_v, w2)
        nat_m = run_native_cli(mult_v)
        iv_m_vals = parse_vcd_final_values(iv_m_vcd)
        iv_p = int(iv_m_vals.get("p", "0"), 2)
        nat_p = native_signal(nat_m, "p")
        check(
            "p=247" in iv_m_out and "p=10000000000" in iv_m_out
            and iv_p == 10000000000 and nat_p == 10000000000,
            f"32x32=64b exact product native vs Icarus: icarus={iv_p} native={nat_p}",
        )

        # 3. Real Drive TEC Verilog files & reference VCDs (when Drive is present)
        drive = None if "--synthetic-only" in sys.argv[2:] else find_drive_copy_root()
        if drive:
            s1 = drive / "06 Electivas" / "Verificación Funcional de Circuitos Integrados" / "Videos" / "S1"
            tb_suma = s1 / "testbench.v"
            ref_suma_vcd = s1 / "testbench.vcd"
            if tb_suma.is_file() and ref_suma_vcd.is_file():
                w3 = tmp / "drive_suma"
                w3.mkdir()
                _, iv_ds_vcd = run_icarus(iv, vv, tb_suma, w3, inc_dir=s1)
                nat_ds = run_native_cli(tb_suma)
                iv_ds_vals = parse_vcd_final_values(iv_ds_vcd)
                ref_ds_vals = parse_vcd_final_values(ref_suma_vcd.read_text(encoding="utf-8", errors="replace"))
                nat_S = native_signal(nat_ds, "S")
                check(
                    iv_ds_vals.get("S") == ref_ds_vals.get("S") == "110"
                    and nat_S == 6,
                    f"Drive testbench.v (suma 2-bit): Icarus={iv_ds_vals.get('S')} RefVCD={ref_ds_vals.get('S')} Native={nat_S}",
                )

            mult_dir = s1 / "Multiplicador_32"
            tb_mult = mult_dir / "multiplier_tb.v"
            ref_mult_vcd = mult_dir / "multiplier_tb.vcd"
            if tb_mult.is_file() and ref_mult_vcd.is_file():
                w4 = tmp / "drive_mult"
                w4.mkdir()
                _, iv_dm_vcd = run_icarus(iv, vv, tb_mult, w4, inc_dir=mult_dir)
                nat_dm = run_native_cli(tb_mult)
                iv_dm_vals = parse_vcd_final_values(iv_dm_vcd)
                ref_dm_vals, ref_t = parse_vcd_values(ref_mult_vcd.read_text(encoding="utf-8", errors="replace"))
                iv_at_ref_t, _ = parse_vcd_values(iv_dm_vcd, max_time=ref_t)
                nat_done = native_signal(nat_dm, "done", 0)
                nat_prod = native_signal(nat_dm, "product", -1)
                iv_prod_int = int(iv_dm_vals.get("product", "0"), 2)
                check(
                    iv_at_ref_t.get("done") == ref_dm_vals.get("done")
                    and iv_at_ref_t.get("product") == ref_dm_vals.get("product")
                    and iv_at_ref_t.get("count") == ref_dm_vals.get("count")
                    and iv_dm_vals.get("done") == "1"
                    and nat_done == 1 and nat_prod == iv_prod_int,
                    f"Drive multiplier_tb.v: @t={ref_t} matches RefVCD (count={ref_dm_vals.get('count')}); end Icarus(done={iv_dm_vals.get('done')},prod={iv_prod_int}) == Native(done={nat_done},prod={nat_prod})",
                )

    print(f"VERILOG_IVERILOG_CROSSCHECK: fails={fails}")
    return 1 if fails else 0


if __name__ == "__main__":
    raise SystemExit(main())
