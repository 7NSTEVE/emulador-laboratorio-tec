"""Offline static-project tests. No host compiler, hardware, make, or SDK is used."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import digital_projects as digital


class DigitalProjects(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        self.root = self.base / "local"
        self.root.mkdir()

    def add(self, name, data):
        p = self.root / name
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data if isinstance(data, bytes) else data.encode())
        return p

    def test_two_units_one_header_makefile_is_data(self):
        self.add("Makefile", "SRC=src\nS_FILES=$(SRC)/main.c $(SRC)/part.cpp\n"
                 "CFLAGS=-std=c++17 -DF_CPU=16000000UL -DTEST=1\n"
                 "all:\n\t@touch never-created\n")
        self.add("src/main.c", '#include "part.h"\n#include <stdio.h>\n')
        self.add("src/part.cpp", '#include "part.h"\n')
        header = self.add("src/part.h", "void test();\n")
        graph = digital.analyze(self.root)
        self.assertEqual(graph, digital.analyze(self.root))
        self.assertEqual(graph["summary"]["statuses"], {"resolved": 4, "external": 1})
        files = {f["path"]: f for f in graph["files"]}
        self.assertEqual(files["Makefile"]["flags"]["standards"], ["c++17"])
        self.assertEqual(files["Makefile"]["flags"]["clockHz"], [16000000])
        self.assertEqual(files["src/part.h"]["sha256"], hashlib.sha256(header.read_bytes()).hexdigest())
        self.assertFalse((self.root / "never-created").exists())

    def test_literal_dependencies_unicode_cycles_and_out_of_root(self):
        self.add("a.h", '#include "b.h"\n/*\n#include "ignored.h"\n*/\n')
        self.add("b.h", '#include "a.h"\n')
        self.add("fuente_\u00f1.c", '#include "notfound.h"\n#include "../other.h"\n'
                 '#include "D:\\file.h"\n#include MACRO\n// #include "ignore.h"\n')
        self.add("loop.h", '#include "loop.h"\n')
        (self.base / "other.h").write_text("outside")
        graph = digital.analyze(self.root)
        self.assertEqual(graph["cycles"], [["a.h", "b.h"], ["loop.h"]])
        self.assertEqual(graph["summary"]["statuses"],
                         {"resolved": 3, "missing": 1, "blocked": 2, "dynamic": 1})
        self.assertIn("fuente_\u00f1.c", [f["path"] for f in graph["files"]])

    def test_arduino_vs_processing_and_ambiguous_library(self):
        for folder in ("lcd1", "lcd2"):
            self.add(folder + "/library.properties", "name=LCD\nversion=1.2\nauthor=private\n")
            self.add(folder + "/LCD.h", "void init();")
        self.add("sketch/a.pde", "#include <LCD.h>\nvoid setup(){}\nvoid loop(){}\n")
        self.add("sketch/b.pde", "void setup(){}\nvoid draw(){ background(0); }")
        self.add("other/p.pde", 'void setup(){ const char* s="void loop()"; }')
        graph = digital.analyze(self.root)
        self.assertEqual(graph["summary"]["pdeCandidates"],
                         {"arduino": 1, "processing": 1, "ambiguous": 1})
        self.assertEqual(graph["links"][0]["status"], "ambiguous")
        self.assertEqual(graph["links"][0]["candidates"], ["lcd1/LCD.h", "lcd2/LCD.h"])
        self.assertNotIn("private", json.dumps(graph))

    def test_local_verilog_and_trace_not_a_circuit(self):
        self.add("unrelated/sum.v", "module sum(); endmodule")
        self.add("dut/sum.v", "module sum(); endmodule")
        self.add("dut/tb.v", '\x60include "sum.v"\nmodule bench;\n'
                 'sum dut();\n$dumpfile("run.vcd");\nendmodule')
        self.add("dut/run.vcd", "$timescale 10 ps $end\n$scope module tb $end\n"
                 "$var wire 4 ! value [3:0] $end\n$scope module dut $end\n"
                 "$var wire 4 ! value [3:0] $end\n$upscope $end\n$upscope $end\n"
                 "$enddefinitions $end\n#0\n$dumpvars\nbx0z1 !\n$end\n#3\nb11 !\n#7")
        graph = digital.analyze(self.root)
        self.assertEqual(graph["summary"]["statuses"], {"resolved": 3})
        self.assertEqual([e["target"] for e in graph["links"]],
                         ["dut/sum.v", "dut/sum.v", "dut/run.vcd"])
        trace = next(f["trace"] for f in graph["files"] if "trace" in f)
        self.assertEqual(trace["timescaleFs"], 10_000)
        self.assertEqual(trace["lastTick"], 7)
        self.assertEqual(trace["signals"][1]["path"], ["tb", "dut", "value"])
        self.assertEqual(trace["changes"], [[0, "!", "x0z1"], [3, "!", "11"]])

    def test_vcd_reports_truncated_unknown_and_backwards_time(self):
        for i, tail in enumerate(("$dumpvars 1!", "#3 1! #2", "0?", "b01 !")):
            self.add(f"bad{i}.vcd", "$var wire 1 ! clk $end $enddefinitions $end " + tail)
        g = digital.analyze(self.root)
        self.assertEqual(g["summary"]["diagnostics"], 4)
        self.assertEqual(g["summary"]["vcdEvents"], 0)

    def test_unselected_branches_have_explicit_condition_and_no_recipe(self):
        self.add("Makefile", "clean:\n\trm -f obsolete.c\n")
        self.add("local.cpp", '#ifdef CONFIG\n#include "modern.h"\n#else\n#include "legacy.h"\n'
                 '#endif\n#include "common.h"\n')
        links = digital.analyze(self.root)["links"]
        self.assertEqual([e["conditionalDepth"] for e in links], [1, 1, 0])
        self.assertEqual([e["reference"] for e in links], ["modern.h", "legacy.h", "common.h"])

    def test_no_isa_inference_from_executable_name(self):
        self.add("Emulator_RISC_V", b"\x7fELF\x02\x01\x01" + bytes(11) + b"\x3e\x00" + bytes(44))
        self.add("bad.elf", b"not an elf")
        self.add("main.asm", '.include "routines.s"\nmain: addi a0,zero,1\necall\n')
        self.add("routines.s", 'end: ret\n')
        g = digital.analyze(self.root)
        elf = next(f["header"] for f in g["files"] if "header" in f)
        self.assertEqual((elf["architecture"], elf["bits"]), ("x86-64", 64))
        self.assertEqual(g["summary"]["diagnostics"], 1)
        self.assertEqual(g["links"][0]["target"], "routines.s")

    def test_budget_and_links(self):
        self.add("foo.c", "012345")
        with mock.patch.object(digital, "MAX_BYTES", 5):
            with self.assertRaisesRegex(ValueError, "input-budget"):
                digital.analyze(self.root)
        try:
            (self.root / "symbolic.c").symlink_to(self.root / "foo.c")
        except (OSError, NotImplementedError):
            return
        with self.assertRaisesRegex(ValueError, "symlink-or-junction"):
            digital.analyze(self.root)

    def test_output_is_new_private_and_outside_input(self):
        self.add("private_name.c", '#include "private_header.h"')
        dest = self.base / "report.json"
        with contextlib.redirect_stdout(io.StringIO()) as out:
            self.assertEqual(digital.main([str(self.root), "--output", str(dest)]), 0)
        self.assertNotIn("private", out.getvalue())
        self.assertNotIn(str(self.base), dest.read_text())
        original = dest.read_bytes()
        with contextlib.redirect_stderr(io.StringIO()):
            for target in (dest, self.root / "new.json"):
                with self.assertRaises(SystemExit):
                    digital.main([str(self.root), "--output", str(target)])
        self.assertEqual(original, dest.read_bytes())
        self.assertFalse((self.root / "new.json").exists())


if __name__ == "__main__":
    unittest.main()
