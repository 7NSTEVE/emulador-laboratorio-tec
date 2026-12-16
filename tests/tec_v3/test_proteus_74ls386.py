"""Independent CDB+DSN, no native software or project files required."""
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
import unittest

import circuit_interchange as ci
import proteus_74ls386 as ls
from test_proteus_v3 import archive, fixture, ints, st


def gate(index=0, pads=(1, 2, 3), package=b"DIL14", model=b"74LS386",
         modfile=b"74XOR2.MDF", extra=b"", open_b=False, letter=None):
    """Two driven inputs and one probe. Y comes first in the DSN record."""
    devices = [(10, b"LOGICSTATE", [(b"Q0", b"", "a")]),
               (11, b"LOGICSTATE", [(b"Q0", b"", None if open_b else "b")]),
               (12, model, [(b"Y", str(pads[2]).encode(), "y"),
                            (b"B", str(pads[1]).encode(), None if open_b else "b"),
                            (b"A", str(pads[0]).encode(), "a")]),
               (13, b"LOGICPROBE", [(b"D0", b"", "y")])]
    db = ints(7, 1, 1, 0) + st(b"ROOT") + bytes(5) + ints(1, 1, 2, 1, 3, 1) + bytes(1)
    db += ints(10, 0, 2, 2, 0) + st(b"Logic") + ints(10, 0, len(devices))
    ds = b"ISIS SCHEMATIC FILE\x1a" + bytes(10)
    wires = {None: 0}
    for x, label in enumerate(("a", "b", "y"), 1):
        if label == "b" and open_b:
            continue
        wires[label] = len(ds)
        ds += bytes.fromhex("001d00000000c09e00000040000001ffffff00ffffff00027f") + b"WIRE\0"
        ds += struct.pack("<HH", 0, 2) + ints(10, x*20, 20, x*20)
    for ident, name, pins in devices:
        ref = b"U9:" + (letter or bytes([65 + index])) if ident == 12 else b""
        db += ints(ident, 1, 0, ident) + st(ref) + ints(len(pins))
        for pin, pad, _ in pins:
            db += st(pin) + st(pad)
        db += ints(0, 91, index) if ident == 12 else ints(0, 0, -1)
        ds += bytes([len(pins), 0]) + st(name) + ints(100*ident, 20, 0, ident, 0, 0) + bytes(1)
        ds += ints(*(wires[label] for _, _, label in pins))
    props = b"{MODFILE=" + modfile + b"}\n{PACKAGE=" + package + b"}\n{ITFMOD=TTLLS}\n" + extra + b"\0"
    db += ints(1, 1) + bytes(2) + ints(1, 1)
    db += ints(91, 1, 0, 0, 0) + st(b"U9") + st(model)*2 + st(package)
    db += ints(4+len(props)) + props + ints(0)
    fs = fixture()
    fs.update({"ROOT.CDB": db, "ROOT.DSN": ds, "SCRIPTS/PWRRAILS.DAT": b"*RAILS\n*BINDINGS\n"})
    return archive(fs)


class LS386Test(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory(prefix="ls386_")
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "xor.pdsprj"

    def load(self, **kwargs):
        raw = gate(**kwargs)
        self.path.write_bytes(raw)
        overlay = ci.import_project(self.path)
        self.assertEqual(self.path.read_bytes(), raw)
        return overlay

    def test_each_section_and_function_table(self):
        for index, pads in enumerate(((1, 2, 3), (5, 6, 4), (8, 9, 10), (12, 13, 11))):
            with self.subTest(section=index):
                overlay = self.load(index=index, pads=pads)
                before = ci.encoded(overlay)
                result = ls.describe(overlay)
                cut = result["isolated_xor"]["12"]
                self.assertEqual(cut["input_order"], ["10.Q0", "11.Q0"])
                self.assertEqual([r["actual"][0] for r in cut["rows"]], [0, 1, "X", 1, 0, "X", "X", "X", "X"])
                for (a, b), y in { (0, 0): 0, (0, 1): 1, (1, 0): 1, (1, 1): 0,
                                   ("X", 1): "X", (0, "X"): "X" }.items():
                    logic = ls.evaluate(overlay, {"10": a, "11": b})["logic"]
                    self.assertEqual(logic["probes"]["13"], y)
                    self.assertEqual(logic["unresolved_devices"], {})
                self.assertEqual(before, ci.encoded(overlay))

    def test_mismatch_keeps_the_component_opaque(self):
        for opts, reason in [({"index": 1, "pads": (4, 5, 6)}, "pinout_mismatch"),
                             ({"index": 2, "pads": (9, 10, 8)}, "pinout_mismatch"),
                             ({"letter": b"B"}, "section_not_confirmed"),
                             ({"package": b"SO14"}, "unverified_package"),
                             ({"modfile": b"OTHER.MDF"}, "unverified_modfile"),
                             ({"extra": b"{MODFILE=74XOR2.MDF}\n"}, "unverified_modfile")]:
            with self.subTest(opts=opts):
                doc = self.load(**opts)
                result = ls.evaluate(doc, {"10": 1, "11": 0})
                self.assertEqual(result["rejected"], {"12": reason})
                self.assertFalse(result["recognized"])
                self.assertEqual(result["logic"]["probes"]["13"], "X")
                self.assertFalse(ls.describe(doc)["isolated_xor"])

    def test_open_input_not_inferred_from_pad_number(self):
        doc = self.load(open_b=True)
        result = ls.evaluate(doc, {"10": 1, "11": 0})
        self.assertIsNone(result["recognized"]["12"]["pins"]["B"]["net"])
        self.assertEqual(result["logic"]["probes"]["13"], "X")
        self.assertEqual(ls.describe(doc)["isolated_xor"], {})

    def test_no_similar_name_match(self):
        doc = self.load(model=b"74LS86")
        result = ls.evaluate(doc, {"10": 1, "11": 0})
        self.assertEqual(result["recognized"], {})
        self.assertEqual(result["logic"]["unresolved_devices"], {"12": "74LS86"})

    def test_immutable_stimuli_and_corpus_failures(self):
        doc = self.load()
        for drives in ({"12": 1}, {"10": True}, {"11": -1}, {"999": "X"}):
            with self.subTest(drives=drives), self.assertRaises(ValueError):
                ls.evaluate(doc, drives)
        changed = ci.edit(doc, [{"id": "11", "field": "drive", "value": 1}])
        with self.assertRaises(ValueError):
            ls.describe(changed)
        self.path.with_name("second.PDSPRJ").write_bytes(self.path.read_bytes())
        self.path.with_name("truncated.PDSPRJ").write_bytes(b"")
        report = ls.audit(self.path.parent)
        self.assertEqual(report["totals"], {"files": 3, "unique": 1, "failed": 1, "verified_units": 1,
                                            "rejected_units": 0, "xor_rows": 9, "shared_clock_rows": 0})
        self.assertEqual(ci.encoded(report), ci.encoded(ls.audit(self.path.parent)))

    def test_coupled_cut_does_not_assume_complementary_outputs(self):
        # A two-gate netlist with deliberately unrelated terminal levels.
        gates = {"10": {"model": "XOR", "nets": {"D0": "u", "D1": "v", "Q": "x"}},
                 "11": {"model": "74LS08", "nets": {"A": "w", "B": "v", "Y": "a"}}}
        cut = ls._check(gates, {"7.Q": "u", "7.$Q$": "w", "8.Q": "v"},
                        {"9.D": ("x", "XOR", ["7.Q", "8.Q"]),
                         "8.D": ("a", "AND", ["7.$Q$", "8.Q"])})
        self.assertEqual(len(cut["rows"]), 27)
        rows = {tuple(row["input"]): row["actual"] for row in cut["rows"]}
        self.assertEqual(rows[1, 1, 1], [0, 1])
        self.assertEqual(rows[0, 0, 0], [0, 0])
        self.assertEqual(rows["X", 0, 1], ["X", 0])


if __name__ == "__main__":
    unittest.main()
