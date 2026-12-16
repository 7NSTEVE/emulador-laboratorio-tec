"""Source->neutral edit->verified replay. All source documents are synthetic."""
from io import BytesIO
import json
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

import circuit_interchange as ci
from ms14_fixture import divider, envelope
from test_proteus_74ls386 import gate as logic_gate
from test_proteus_verified import named_wires
from test_proteus_v3 import archive, fixture, ints, st


def inverter():
    """CDB7 + two DSN wires: LOGICSTATE -> NOT (output slot first) -> LOGICPROBE."""
    fs = fixture()
    db = ints(7, 1, 1, 0) + st(b'ROOT') + bytes(5) + ints(1, 1, 2, 1, 3, 1) + bytes(1)
    db += ints(10, 0, 2, 2, 0) + st(b'Inverter') + ints(10, 0, 3)
    ds = b'ISIS SCHEMATIC FILE\x1a' + bytes(10)

    def wire(x):
        header = bytes.fromhex('001d00000000c09e00000040000001ffffff00ffffff00027f') + b'WIRE\0'
        return header + struct.pack('<HH', 0, 2) + ints(x, 20, x+10, 20)

    p1 = len(ds)
    ds += wire(10)
    p2 = len(ds)
    ds += wire(30)
    for oid, model, pins, wires in [(1, b'LOGICSTATE', [b'Q0'], [p1]),
                                    (2, b'NOT', [b'Q', b'D'], [p2, p1]),
                                    (3, b'LOGICPROBE', [b'D0'], [p2])]:
        db += ints(oid, 1, 0, oid) + st(b'') + ints(len(pins))
        for pin in pins:
            db += st(pin) + st(b'')
        db += ints(0, 0, -1)
        ds += bytes([len(pins), 0]) + st(model) + ints(10*oid, 20, 0, oid, 0, 0) + bytes(1) + ints(*wires)
    fs['ROOT.CDB'] = db + ints(1, 1) + bytes(2) + ints(1, 0, 0)
    fs['ROOT.DSN'] = ds
    return archive(fs)


def change(ident, field, value):
    return {"id": ident, "field": field, "value": value}


class CircuitInterchangeTest(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory(prefix="circuit_")
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.ms = self.root / "dual source.ms14"
        self.pds = self.root / "dual source.PDSPRJ"
        self.out = self.root / "edited.json"

    def test_edited_dc_result_and_readonly_original(self):
        raw = divider()
        self.ms.write_bytes(raw)
        original = ci.import_project(self.ms)
        rev = ci.edit(original, [change("2", "valueSI", 1000), change("2", "alias", "load")])
        ci.save(rev, self.out)
        replay = ci.reload_project(self.out, self.ms)
        self.assertAlmostEqual(original["view"]["result"]["voltages_V"]["N102"], 10/3)
        self.assertAlmostEqual(replay["view"]["result"]["voltages_V"]["N102"], 2.5)
        self.assertEqual(replay["view"]["aliases"], {"2": "load"})
        self.assertEqual(replay["projection"], original["projection"])
        self.assertEqual(replay, rev)
        with self.assertRaises(FileExistsError):
            ci.save(rev, self.ms)
        with self.assertRaises(FileExistsError):
            ci.save(rev, self.out)
        self.assertEqual(self.ms.read_bytes(), raw)

    def test_no_false_dc_or_unvalidated_scalar(self):
        self.ms.write_bytes(divider(extra=True))
        original = ci.import_project(self.ms)
        edited = ci.edit(original, [change("2", "valueSI", 1500)])
        self.assertFalse(edited["view"]["readyForDC"])
        self.assertNotIn("result", edited["view"])
        self.assertIn("outside_dc_subset", edited["view"]["diagnostics"])
        for val in (True, 0, -1, float("inf"), float("nan"), "5V", None):
            with self.subTest(value=val), self.assertRaises(ValueError):
                ci.edit(original, [change("2", "valueSI", val)])

    def test_tampered_projection_result_and_replaced_original(self):
        self.ms.write_bytes(divider())
        original = ci.import_project(self.ms)
        altered = json.loads(ci.encoded(original))
        altered["view"]["result"]["voltages_V"]["N102"] = 99
        ci.save(altered, self.out)
        with self.assertRaisesRegex(ValueError, "differs"):
            ci.reload_project(self.out, self.ms)
        altered = json.loads(ci.encoded(original))
        altered["projection"]["ports"] = []
        with self.assertRaisesRegex(ValueError, "differs"):
            ci.verify(altered, self.ms)
        self.ms.write_bytes(divider(r2="6k"))
        with self.assertRaisesRegex(ValueError, "wrong source"):
            ci.verify(original, self.ms)

    def test_stimulus_and_pin_edit_with_verified_replay(self):
        raw = inverter()
        self.pds.write_bytes(raw)
        original = ci.import_project(self.pds)
        self.assertEqual(original["view"]["logic"]["probes"], {"3": "X"})
        for bit in (0, 1):
            rev = ci.edit(original, [change("1", "drive", bit)])
            self.assertEqual(rev["view"]["logic"]["probes"]["3"], 1-bit)
        net = original["projection"]["pin_map"]["1"]["nets"]["Q0"]
        rev2 = ci.edit(rev, [change("3", "inputNet", ["D0", net])])
        ci.save(rev2, self.out)
        replay = ci.reload_project(self.out, self.pds)
        self.assertEqual(replay["view"]["logic"]["probes"]["3"], 1)
        self.assertEqual(replay["projection"], original["projection"])
        self.assertEqual(self.pds.read_bytes(), raw)
        for op in (change("2", "drive", 1), change("1", "drive", False),
                   change("2", "inputNet", ["Q", net]), change("2", "inputNet", ["D", "bad"]),
                   change("1", "alias", "\r"), change("4", "alias", "X")):
            with self.subTest(op=op), self.assertRaises(ValueError):
                ci.edit(original, [op])

    def test_unknown_preservation_and_no_implicit_label_merge(self):
        fs = fixture(bridge=False, label=b"NET")
        fs["SCRIPTS/unread.bin"] = b"\x00\xff"
        raw = archive(fs)
        self.pds.write_bytes(raw)
        original = ci.import_project(self.pds)
        rev = ci.edit(original, [change("12", "alias", "X")])
        restored = ci.verify(rev, self.pds)
        pins = restored["view"]["pin_map"]
        self.assertNotEqual(pins["12"]["nets"]["P"], pins["49"]["nets"]["P"])
        self.assertEqual(restored["projection"]["counts"]["opaque_members"], 1)
        self.assertEqual(restored["view"]["logic"]["unresolved_devices"], {"12": "TEST", "49": "TEST"})
        self.assertEqual(self.pds.read_bytes(), raw)
        fs["SCRIPTS/unread.bin"] = b"\x00\xfe"
        self.pds.write_bytes(archive(fs))
        with self.assertRaisesRegex(ValueError, "wrong source"):
            ci.verify(rev, self.pds)

    def test_gate_input_edit_replays_without_rewriting_proteus(self):
        def with_resource(payload):
            seed = logic_gate(model=b"74LS08", modfile=b"74AND2.MDF")
            buffer = BytesIO()
            with ZipFile(BytesIO(seed)) as incoming, ZipFile(buffer, "w") as out:
                for name in incoming.namelist():
                    out.writestr(ZipInfo(name), incoming.read(name), compress_type=ZIP_DEFLATED)
                out.writestr(ZipInfo("SCRIPTS/uninterpreted.bin"), payload, compress_type=ZIP_DEFLATED)
            return buffer.getvalue()

        def bindings(doc, section):
            return {(key, pin): net for key, row in doc[section]["pin_map"].items()
                    for pin, net in row["nets"].items()}

        def truth(doc):
            outcomes = []
            for a, b in ((0, 0), (0, 1), (1, 0), (1, 1)):
                view = ci.edit(doc, [change("10", "drive", a), change("11", "drive", b)])["view"]
                outcomes.append(view["logic"]["probes"]["13"])
            return outcomes

        payload = b"\x00\xff\x41\x80"
        raw = with_resource(payload)
        self.pds.write_bytes(raw)
        original = ci.import_project(self.pds)
        source_id = ci.digest(raw)
        before = ci.encoded(original)
        base = bindings(original, "projection")
        net_a, net_b, net_y = base["10", "Q0"], base["11", "Q0"], base["13", "D0"]
        self.assertEqual(len({net_a, net_b, net_y}), 3)
        self.assertEqual(base, {("10", "Q0"): net_a, ("11", "Q0"): net_b, ("12", "A"): net_a,
                                ("12", "B"): net_b, ("12", "Y"): net_y, ("13", "D0"): net_y})
        expected = {**base, ("12", "B"): net_a}
        operation = change("12", "inputNet", ["B", net_a])
        revision = ci.edit(original, [operation])
        ci.save(revision, self.out)
        exported = self.out.read_bytes()
        replayed = ci.reload_project(self.out, self.pds)

        # Change the gate itself, not the observation point.
        self.assertEqual(truth(original), [0, 0, 0, 1])
        self.assertEqual(truth(replayed), [0, 0, 1, 1])
        self.assertEqual(bindings(replayed, "view"), expected)
        self.assertEqual(bindings(replayed, "projection"), base)
        self.assertEqual(replayed["changes"], [operation])
        self.assertEqual(ci.encoded(replayed), exported)
        self.assertEqual(replayed["projection"], original["projection"])
        self.assertEqual(replayed["source"]["sha256"], source_id)
        self.assertIn("neutral_only", replayed["limits"])
        self.assertIn("no_source_tool_parity", replayed["limits"])

        # Embedded bytes and pin records remain tied to the original archive.
        entries = {member["path"]: member for member in replayed["projection"]["members"]}
        self.assertEqual(entries["SCRIPTS/UNINTERPRETED.BIN"]["coverage"], "opaque")
        self.assertEqual(entries["SCRIPTS/UNINTERPRETED.BIN"]["sha256"], ci.digest(payload))
        with ZipFile(BytesIO(raw)) as src:
            self.assertEqual({name.upper(): ci.digest(src.read(name)) for name in src.namelist()},
                             {name: member["sha256"] for name, member in entries.items()})
        for existing in (self.pds, self.out):
            with self.subTest(existing=existing.name), self.assertRaises(FileExistsError):
                ci.save(revision, existing)

        for bad_pin, bad_net in (("Y", net_a), ("B", "label-not-a-net-id")):
            with self.subTest(pin=bad_pin, net=bad_net), self.assertRaisesRegex(ValueError, "supported input or net"):
                ci.edit(original, [change("12", "inputNet", [bad_pin, bad_net])])

        # A shared printed label still cannot select either physical island.
        labeled_path = self.root / "shared-label.pdsprj"
        labeled_path.write_bytes(named_wires(False))
        labeled = ci.import_project(labeled_path)
        ds = labeled["projection"]["sections"]["dsn"]
        self.assertEqual([group["labels"] for group in ds["explicit_groups"].values()], [["CLOCK"], ["CLOCK"]])
        with self.assertRaisesRegex(ValueError, "supported input or net"):
            ci.edit(labeled, [change("49", "inputNet", ["D0", "CLOCK"])])

        for target in ("view", "member"):
            with self.subTest(tampering=target):
                forged = json.loads(exported)
                if target == "view":
                    forged["view"]["pin_map"]["12"]["nets"]["B"] = net_b
                else:
                    forged["projection"]["members"][-1]["sha256"] = "0" * 64
                path = self.root / f"forged-{target}.json"
                ci.save(forged, path)
                with self.assertRaisesRegex(ValueError, "projection or derived result differs"):
                    ci.reload_project(path, self.pds)

        alternate = self.root / "changed-resource.pdsprj"
        alternate.write_bytes(with_resource(b"\x00\xfe\x41\x80"))
        self.assertEqual(ci.import_project(alternate)["projection"]["sections"], original["projection"]["sections"])
        with self.assertRaisesRegex(ValueError, "wrong source"):
            ci.reload_project(self.out, alternate)
        self.assertEqual(self.pds.read_bytes(), raw)
        self.assertEqual(self.out.read_bytes(), exported)
        self.assertEqual(ci.encoded(original), before)

    def test_batch_accounting_and_retained_failures(self):
        self.ms.write_bytes(envelope(b"<MSMElectronicsWorkbench><Project/></MSMElectronicsWorkbench>"))
        self.pds.write_bytes(inverter())
        (self.root / "broken.pdsprj").write_bytes(archive(fixture(dangling=True)))
        report = ci.corpus(self.root)
        self.assertEqual(report, ci.corpus(self.root))
        self.assertNotIn("dual source", json.dumps(report))
        ms, pds = (report["formats"][fmt] for fmt in ("ms14", "pdsprj"))
        self.assertEqual((ms["files"], ms["imported"], ms["edited"], ms["neutral_roundtrips"]), (1, 0, 0, 1))
        self.assertEqual((pds["files"], pds["imported"], pds["edited"], pds["failed"]), (2, 1, 1, 1))
        self.assertEqual(pds["known_nets"], 2)

    def test_cli_reload_then_extend(self):
        self.pds.write_bytes(inverter())
        out2 = self.root / "edited2.json"
        command = [sys.executable, "-B", ci.__file__, "--source", str(self.pds)]
        for bit, out, args in [(0, self.out, []), (1, out2, ["--resume", str(self.out)])]:
            result = subprocess.check_output(command + args + ["--change", json.dumps(change("1", "drive", bit)),
                                                              "--output", str(out)], cwd=self.root, timeout=20)
            self.assertEqual(json.loads(result)["change_count"], bit+1)
            self.assertEqual(ci.reload_project(out, self.pds)["view"]["logic"]["probes"]["3"], 1-bit)


class LogicTest(unittest.TestCase):
    def test_gray_encoder_exhaustive(self):
        # Reverse topological order, using pin names rather than pin indices.
        netlist = {f"p{i}": {"model": "LOGICPROBE (BIG)", "nets": {"D0": f"g{i}" if i < 3 else "b3"}}
                   for i in range(4)}
        for i in range(3):
            netlist[f"xor{i}"] = {"model": "XOR", "nets": {"D1": f"b{i+1}", "Q": f"g{i}", "D0": f"b{i}"}}
        for i in range(4):
            netlist[str(i)] = {"model": "LOGICSTATE", "nets": {"Q0": f"b{i}"}}
        for n in range(16):
            result = ci.propagate(netlist, {str(i): n >> i & 1 for i in range(4)})
            self.assertEqual(sum(result["probes"][f"p{i}"] << i for i in range(4)), n ^ (n >> 1))

    def test_unknowns_are_not_forced_to_zero(self):
        netlist = {"src": {"model": "LOGICSTATE", "nets": {"Q0": "a"}},
                   "gate": {"model": "AND_3", "nets": {"D0": "a", "D1": None, "D2": "b", "Q": "c"}},
                   "inv": {"model": "NOT", "nets": {"D": "b", "Q": "b"}},
                   "probe": {"model": "LOGICPROBE", "nets": {"D0": "c"}}}
        self.assertEqual(ci.propagate(netlist, {"src": 1})["probes"]["probe"], "X")
        self.assertEqual(ci.propagate(netlist, {"src": 0})["probes"]["probe"], 0)
        for other in ({"model": "LOGICSTATE", "nets": {"Q0": "a"}},
                      {"model": "4013", "nets": {"unknown": "a"}}):
            res = ci.propagate({**netlist, "other": other}, {"src": 0})
            self.assertEqual(res["probes"]["probe"], "X")
            self.assertIn("a", res["ambiguous_nets"])


if __name__ == "__main__":
    unittest.main()
