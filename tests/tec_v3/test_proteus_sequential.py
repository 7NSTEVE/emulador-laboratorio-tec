"""Independent synthetic CDB7/DSN fixtures; no local Drive files are used."""
import argparse
import io
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
import zipfile

import circuit_interchange as ci
import proteus_verified as verified
from proteus_sequential import simulate, timing
from test_proteus_v3 import ints, st


def source(mode="direct"):
    """Two-terminal wires or explicit, three-terminal junctions. No label joins."""
    devices = [(11, "LOGICSTATE", {"Q0": "clock"}), (12, "LOGICSTATE", {"Q0": "set"}),
               (13, "LOGICSTATE", {"Q0": "reset"}), (14, "LOGICSTATE", {"Q0": "data"})]
    # Pin order deliberately differs from the order in the function table.
    ff = {"D": "data", "Q": "out", "CLK": "clock", "$Q$": "neg", "R": "reset", "S": "set"}
    if mode == "toggle":
        ff["D"] = "neg"
    if mode == "floating":
        ff["S"] = ff["R"] = None
    two_clocks = mode in ("clock_complement", "clock_swapped", "clock_open", "set_open")
    if two_clocks:
        devices.append((15, "LOGICSTATE", {"Q0": "clock_complement"}))
        ff["$Q$"] = None
        if mode == "clock_swapped":
            ff["CLK"] = "clock_complement"
    devices += [(21, "4013", ff), (31, "LOGICPROBE", {"D0": "out"})]
    if two_clocks:
        other = {**ff, "CLK": "clock" if mode == "clock_swapped" else "clock_complement", "Q": "out2"}
        if mode == "clock_open":
            other["CLK"] = None
        if mode == "set_open":
            other["S"] = None
        devices += [(22, "4013", other), (33, "LOGICPROBE", {"D0": "out2"})]
    else:
        devices.append((32, "LOGICPROBE (BIG)", {"D0": "neg"}))
    if mode == "shift":
        devices += [(22, "4013", {**ff, "D": "out", "Q": "out2", "$Q$": None}),
                    (33, "LOGICPROBE", {"D0": "out2"})]
    if mode == "contended":
        devices += [(15, "LOGICSTATE", {"Q0": "out"})]
    if mode == "generated":
        devices += [(22, "4013", {**ff, "CLK": "out", "Q": "out2", "$Q$": None}),
                    (33, "LOGICPROBE", {"D0": "out2"})]
    return schematic_archive(devices)


def schematic_archive(devices, *, sheet=b"FlipFlop", labels=None):
    wires = {}
    for oid, _, pins in devices:
        for pin, net in pins.items():
            if net is not None:
                wires.setdefault(net, []).append((oid, pin))
    ds = b"ISIS SCHEMATIC FILE\x1a" + bytes(10)
    pointers, junctions = {}, []
    header = bytes.fromhex("001d00000000c09e00000040000001ffffff00ffffff00027f") + b"WIRE\0"
    for i, (net, terminals) in enumerate(wires.items(), 1):
        if len(terminals) < 2:
            continue
        label = (labels or {}).get(net)
        label_prefix = struct.pack("<H", bool(label))
        if label:
            label_prefix += b"\xff" + st(label) + bytes(47) + b"WIRE LABEL" + bytes(5)
        x = i * 100
        if len(terminals) == 2:
            pointers[terminals[0]] = pointers[terminals[1]] = len(ds)
            ds += header + label_prefix + struct.pack("<H", 2) + ints(x, 20, x+10, 20)
        else:
            group = []
            for j, pin in enumerate(terminals):
                pointers[pin] = len(ds)
                group.append(len(ds))
                ds += header + (label_prefix if j == 0 else bytes(2))
                ds += struct.pack("<H", 2) + ints(x, 20, x+10, j*20)
            junctions.append(b"\x01" + ints(x, 20, *group, *([0]*(4-len(group)))))
    ds += b"".join(junctions)
    db = ints(7, 1, 1, 0) + st(b"ROOT") + bytes(5) + ints(1, 1, 2, 1, 3, 1) + bytes(1)
    db += ints(10, 0, 2, 2, 0) + st(sheet) + ints(10, 0, len(devices))
    for oid, model, pins in devices:
        db += ints(oid, 1, 0, oid) + st(b"") + ints(len(pins))
        for pin in pins:
            db += st(pin.encode()) + st(b"")
        db += ints(0, 0, -1)
        ds += bytes([len(pins), 0]) + st(model.encode()) + ints(10*oid, 20, 0, oid, 0, 0) + bytes(1)
        ds += ints(*(pointers.get((oid, p), 0) for p in pins))
    files = {"PROJECT.XML": b'<PROJECT><TIMESTAMP RELEASE="813" FILEVER="830"/></PROJECT>',
             "SCRIPTS/PWRRAILS.DAT": b"*RAILS\n*BINDINGS\n",
             "ROOT.CDB": db + ints(1, 1) + bytes(2) + ints(1, 0, 0), "ROOT.DSN": ds}
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as z:
        for name, data in files.items():
            z.writestr(zipfile.ZipInfo(name), data)
    return out.getvalue()


def gray_archive(*, reverse_bus=False, open_gate=False):
    # Non-monotonic IDs and pin order separate physical wiring from bus order.
    bus = ("b0", "b1", "b2", "b3")
    devices = [(65, "LOGICPROBE", {"D0": "g2"}),
               (12, "XOR", {"D1": "b2", "Q": "g1", "D0": None if open_gate else "b1"}),
               (41, "XOR", {"Q": "g0", "D0": "b0", "D1": "b1"}),
               (33, "XOR", {"D0": "b2", "D1": "b3", "Q": "g2"}),
               (36, "LOGICPROBE", {"D0": "g1"}),
               (28, "LOGICPROBE", {"D0": "b3"}),
               (23, "LOGICPROBE", {"D0": "g0"})]
    devices += [(oid, "LOGICSTATE", {"Q0": net})
                for oid, net in zip((43, 11, 52, 14), bus[::-1] if reverse_bus else bus)]
    return schematic_archive(devices, sheet=b"Gray4", labels={"b1": b"BUS_1"})


def gray_frames():
    return [{"t_ns": 1000*n, "drives": {"43": n & 1, "11": (n >> 1) & 1,
                                      "52": (n >> 2) & 1, "14": (n >> 3) & 1}}
            for n in range(16)]


def project(mode="direct"):
    with TemporaryDirectory() as directory:
        path = Path(directory) / "logic.pdsprj"
        raw = source(mode)
        path.write_bytes(raw)
        overlay = ci.import_project(path)
        if path.read_bytes() != raw:
            raise AssertionError("synthetic source changed")
        return overlay


def frames(*signals, step=1000):
    return [{"t_ns": i*step, "drives": dict(zip(("11", "12", "13", "14"), vector))}
            for i, vector in enumerate(signals)]


def complementary_clock_frames():
    # CLK, SET, RESET, D. Reset first; each data transition is separated from
    # the clocks' transitions. Clock 15 is an explicit second stimulus, not
    # a gate-derived clock or an alias inferred from a printed label.
    stream = frames((0, 0, 1, 0), (0, 0, 0, 0), (0, 0, 0, 1), (1, 0, 0, 1),
                    (0, 0, 0, 1), (0, 0, 0, 0), (1, 0, 0, 0), (0, 0, 0, 0))
    for row in stream:
        row["drives"]["15"] = 1 - row["drives"]["11"]
    return stream


def pairs(result):
    return [(row["settled_probes"]["31"], row["settled_probes"]["32"]) for row in result["trace"]]


def table1():
    # [CLK,S,R,D] -> Q,Qbar. Include a high-level data change (no edge).
    values = [(0, 0, 0, 0), (1, 0, 0, 0), (1, 0, 0, 1), (0, 0, 0, 1),
              (1, 0, 0, 1), ("X", 0, 1, "X"), ("X", 1, 0, "X"),
              ("X", 1, 1, "X"), (0, 0, 0, 1)]
    expected = [("X", "X"), (0, 1), (0, 1), (0, 1), (1, 0),
                (0, 1), (1, 0), (1, 1), ("X", "X")]
    return simulate(project(), frames(*values)), expected


def divider():
    values = [(0, 0, 1, "X"), (0, 0, 0, "X")] + [(c, 0, 0, "X") for c in [1, 0]*8]
    expected = [(0, 1), (0, 1)] + [(n % 2, 1 - n % 2) for n in range(1, 9) for _ in range(2)]
    return simulate(project("toggle"), frames(*values)), expected


def evidence():
    report = {"schema": "tec.proteus-cd4013-check/1", "fixture": "synthetic_pdsprj_only", "cases": {}}
    for name, make in (("ti_table_1_and_retention", table1), ("divide_by_two", divider)):
        result, expected = make()
        if pairs(result) != expected:
            raise AssertionError(name)
        report["cases"][name] = {"expected_probes_Q_Qbar": expected, "verified": True, "result": result}
    return report


class SequentialTest(unittest.TestCase):
    def test_table_1_and_release(self):
        result, expected = table1()
        self.assertEqual(pairs(result), expected)

    def test_feedback_counts_edges_without_double_clocking(self):
        result, expected = divider()
        self.assertEqual(pairs(result), expected)
        self.assertEqual(result["trace"][2]["sampled_inputs"]["21"]["D"], 1)
        self.assertEqual(result["trace"][3]["sampled_inputs"]["21"]["D"], 0)

    def test_parallel_sampling_of_two_halves(self):
        run = simulate(project("shift"), frames((0, 0, 1, 1), (0, 0, 0, 1), (1, 0, 0, 1),
                                                (0, 0, 0, 0), (1, 0, 0, 0)))
        self.assertEqual(run["half_count"], 2)
        self.assertEqual([(r["settled_probes"]["31"], r["settled_probes"]["33"]) for r in run["trace"]],
                         [(0, 0), (0, 0), (1, 0), (1, 0), (0, 1)])

    def test_complementary_clocks_explicit_partition_and_edges(self):
        # N3 witness: hard-coded pin partitions, not a rehash of the writer's
        # own offsets. N5 witness: independently expected values at each
        # settled probe after a transition. Neither is native Proteus parity.
        expected = [(0, 0), (0, 0), (0, 0), (1, 0), (1, 1), (1, 1), (0, 1), (0, 0)]
        stimulus = complementary_clock_frames()
        raw_hashes = set()
        for mode, swapped in (("clock_complement", False), ("clock_swapped", True)):
            with self.subTest(mode=mode), TemporaryDirectory() as directory:
                path = Path(directory) / "clock-polarity.pdsprj"
                raw = source(mode)
                path.write_bytes(raw)
                raw_hashes.add(ci.digest(raw))
                input_a, input_b = ("15", "11") if swapped else ("11", "15")
                controls = {"21": {"CLK": input_a, "R": "13", "S": "12"},
                            "22": {"CLK": input_b, "R": "13", "S": "12"}}
                expected_groups = {frozenset(group) for group in (
                    (input_a + ".Q0", "21.CLK"), (input_b + ".Q0", "22.CLK"),
                    ("12.Q0", "21.S", "22.S"), ("13.Q0", "21.R", "22.R"),
                    ("14.Q0", "21.D", "22.D"), ("21.Q", "31.D0"), ("22.Q", "33.D0"),
                )}
                report = verified.assess(path)
                self.assertTrue(report["ready"], report["blockers"])
                self.assertFalse(report["simulated"])
                self.assertEqual(report["sha256"], ci.digest(raw))
                self.assertEqual(report["clock_and_controls"], controls)
                self.assertEqual(report["probes"], ["31", "33"])
                self.assertEqual((report["explicit_nets"], report["candidate_nets_not_used"]), (7, 7))
                sections = ci.import_project(path, derive_view=False)["projection"]["sections"]
                cdb, dsn = sections["cdb"], sections["dsn"]
                self.assertEqual((cdb["instance_count"], cdb["pin_count"], len(dsn["wires"]), len(dsn["nodes"])),
                                 (9, 19, 13, 3))
                self.assertEqual({(row["instance"], row["pin"]) for row in dsn["unassigned"]},
                                 {(21, "$Q$"), (22, "$Q$")})
                observed_groups = {
                    frozenset(f'{p["instance"]}.{p["pin"]}' for p in entry["terminals"])
                    for entry in dsn["explicit_groups"].values()
                }
                self.assertEqual(observed_groups, expected_groups)

                run = verified.simulate_verified(path, stimulus, vdd=5)
                self.assertTrue(run["simulated"])
                self.assertEqual(run["decision"], "digital_subset_evaluated")
                self.assertEqual(run["timing"]["minimum_frame_ns"], 640)
                trace = run["trace"]
                self.assertEqual([row["t_ns"] for row in trace], [1000*i for i in range(8)])
                levels = [(row["sampled_inputs"]["21"]["CLK"], row["sampled_inputs"]["22"]["CLK"])
                          for row in trace]
                self.assertEqual(levels, [(row["drives"][input_a], row["drives"][input_b]) for row in stimulus])
                observed = [(row["settled_probes"]["31"], row["settled_probes"]["33"]) for row in trace]
                self.assertEqual(observed, [(b, a) for a, b in expected] if swapped else expected)
                changes = [[trace[i]["t_ns"] for i in range(1, len(trace)) if observed[i][p] != observed[i-1][p]]
                           for p in range(2)]
                self.assertEqual(changes, [[4000, 7000], [3000, 6000]] if swapped else [[3000, 6000], [4000, 7000]])
                self.assertEqual(path.read_bytes(), raw)
        self.assertEqual(len(raw_hashes), 2)

    def test_gray_zip_explicit_partition_and_bus_reversal(self):
        fixtures = [gray_archive(), gray_archive(reverse_bus=True)]
        expected_codes = [0, 1, 3, 2, 6, 7, 5, 4, 12, 13, 15, 14, 10, 11, 9, 8]
        bit_reverse_indices = [0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15]
        expected = [
            {frozenset(group) for group in (
                ("43.Q0", "41.D0"), ("11.Q0", "41.D1", "12.D0"),
                ("52.Q0", "12.D1", "33.D0"), ("14.Q0", "33.D1", "28.D0"),
                ("41.Q", "23.D0"), ("12.Q", "36.D0"), ("33.Q", "65.D0"),
            )},
            {frozenset(group) for group in (
                ("14.Q0", "41.D0"), ("52.Q0", "41.D1", "12.D0"),
                ("11.Q0", "12.D1", "33.D0"), ("43.Q0", "33.D1", "28.D0"),
                ("41.Q", "23.D0"), ("12.Q", "36.D0"), ("33.Q", "65.D0"),
            )},
        ]
        outcomes, manifest = [], []
        for i, raw in enumerate(fixtures):
            with self.subTest(reversed_bus=bool(i)), TemporaryDirectory() as directory:
                path = Path(directory) / "gray4.pdsprj"
                path.write_bytes(raw)
                import_view = ci.import_project(path, derive_view=False)
                cdb, dsn = (import_view["projection"]["sections"][name] for name in ("cdb", "dsn"))
                self.assertEqual((cdb["instance_count"], cdb["pin_count"]), (11, 17))
                self.assertEqual((len(dsn["wires"]), len(dsn["nodes"]), dsn["counts"]["bad_endpoint_counts"]),
                                 (13, 3, 0))
                self.assertEqual(dsn["unassigned"], [])
                groups = {frozenset(f'{p["instance"]}.{p["pin"]}' for p in group["terminals"])
                          for group in dsn["explicit_groups"].values()}
                self.assertEqual(groups, expected[i])
                self.assertEqual(len(dsn["candidate_groups_same_label"]), 7)
                manifest.append({member["path"]: member["sha256"]
                                 for member in import_view["projection"]["members"]})
                stimulus = gray_frames()
                run = verified.simulate_verified(path, stimulus)
                self.assertTrue(run["simulated"])
                self.assertEqual(run["decision"], "digital_subset_evaluated")
                self.assertEqual(run["sha256"], ci.digest(raw))
                self.assertEqual(run["clock_and_controls"], {})
                self.assertEqual(run["timing"], {"model": "ideal_combinational_no_delays"})
                self.assertEqual([{"t_ns": row["t_ns"], "drives": row["drives"]} for row in run["trace"]],
                                 stimulus)
                codes = [sum(row["settled_probes"][key] << bit for bit, key in enumerate(("23", "36", "65", "28")))
                         for row in run["trace"]]
                self.assertEqual(codes, [expected_codes[j] for j in bit_reverse_indices] if i else expected_codes)
                self.assertEqual(len(set(codes)), 16)
                self.assertEqual(path.read_bytes(), raw)
                outcomes.append(codes)
        self.assertEqual(set(manifest[0]), set(manifest[1]))
        self.assertEqual({key for key, sha in manifest[0].items() if manifest[1][key] != sha}, {"ROOT.DSN"})
        self.assertEqual([n for n, (a, b) in enumerate(zip(*outcomes)) if a == b], [0, 6, 9, 15])
        self.assertTrue(all((a ^ b).bit_count() == 1 for a, b in zip(outcomes[0], outcomes[0][1:])))

    def test_gray_zip_blocks_physically_open_input_with_bus_label_present(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / "gray4-open.pdsprj"
            raw = gray_archive(open_gate=True)
            path.write_bytes(raw)
            doc = ci.import_project(path, derive_view=False)
            dsn = doc["projection"]["sections"]["dsn"]
            self.assertEqual([(pin["instance"], pin["pin"]) for pin in dsn["unassigned"]], [(12, "D0")])
            labeled = [group for group in dsn["explicit_groups"].values() if group["labels"] == ["BUS_1"]]
            self.assertEqual(len(labeled), 1)
            self.assertEqual({(p["instance"], p["pin"]) for p in labeled[0]["terminals"]},
                             {(11, "Q0"), (41, "D1")})
            with (patch.object(ci, "propagate", side_effect=AssertionError("unexpected propagation")),
                  self.assertRaises(verified.Blocked) as caught):
                verified.simulate_verified(path, gray_frames())
            self.assertEqual(caught.exception.report["blockers"], {"open_input": ["12.D0"]})
            self.assertFalse(caught.exception.report["simulated"])
            self.assertEqual(path.read_bytes(), raw)

    def test_complementary_clock_fixture_blocks_missing_terminals(self):
        for mode, category, terminal in (("clock_open", "open_input", "22.CLK"),
                                         ("set_open", "open_4013_control", "22.S")):
            with self.subTest(mode=mode), TemporaryDirectory() as directory:
                path = Path(directory) / "missing-terminal.pdsprj"
                raw = source(mode)
                path.write_bytes(raw)
                with (patch.object(verified.seq, "simulate", side_effect=AssertionError("unexpected execution")),
                      patch.object(ci, "propagate", side_effect=AssertionError("unexpected propagation")),
                      self.assertRaises(verified.Blocked) as caught):
                    verified.simulate_verified(path, None)
                report = caught.exception.report
                self.assertIn(terminal, report["blockers"][category])
                self.assertFalse(report["simulated"])
                self.assertNotIn("trace", report)
                self.assertEqual(path.read_bytes(), raw)

    def test_floating_set_reset_and_partial_unknown(self):
        run = simulate(project("floating"), frames((0, 0, 1, 1), (1, 0, 1, 1)))
        self.assertEqual(run["unconnected_inputs"], {"21": ["S", "R"]})
        self.assertEqual(pairs(run), [("X", "X")] * 2)
        run = simulate(project(), frames((0, "X", 1, 1), (0, 1, "X", 1), (0, 0, 0, 1)))
        self.assertEqual(pairs(run), [("X", 1), (1, "X"), ("X", "X")])

    def test_uncertain_edge_or_data(self):
        run = simulate(project(), frames((0, 0, 1, 1), (0, 0, 0, 1), ("X", 0, 0, 1),
                                         (0, 0, 0, "X"), (1, 0, 0, "X")))
        self.assertEqual(pairs(run), [(0, 1), (0, 1)] + [("X", "X")]*3)

    def test_contested_and_generated_clock(self):
        stream = frames((0, 1, 0, 1))
        stream[0]["drives"]["15"] = 0
        run = simulate(project("contended"), stream)
        self.assertEqual(pairs(run), [("X", 0)])
        self.assertTrue(run["ambiguous_nets"])
        run = simulate(project("generated"), frames((0, 1, 0, 1)))
        self.assertEqual(run["unsupported_4013"], {"22": "derived_or_undriven_control"})
        self.assertEqual(run["trace"][0]["settled_probes"]["33"], "X")

    def test_minimum_settlement_and_voltage_profiles(self):
        doc = project()
        for vdd, minimum in ((5, 640), (10, 290), (15, 215)):
            self.assertEqual(timing(vdd)["minimum_frame_ns"], minimum)
            self.assertEqual(pairs(simulate(doc, frames((0, 0, 0, 1), (1, 0, 0, 1), step=minimum),
                                            vdd=vdd))[-1], (1, 0))
            with self.assertRaisesRegex(ValueError, "settlement"):
                simulate(doc, frames((0, 0, 0, 1), (1, 0, 0, 1), step=minimum-1), vdd=vdd)
        for voltage in (True, 0, 3.3, 18, 19):
            with self.assertRaisesRegex(ValueError, "VDD"):
                simulate(doc, frames((0, 0, 0, 1)), vdd=voltage)

    def test_no_invented_order_at_coincident_edges(self):
        with self.assertRaisesRegex(ValueError, "setup"):
            simulate(project(), frames((0, 0, 0, 0), (1, 0, 0, 1)))
        with self.assertRaisesRegex(ValueError, "release"):
            simulate(project(), frames((0, 0, 1, 0), (1, 0, 0, 0)))

    def test_overlay_stimuli_and_snapshot_scope(self):
        overlay = ci.edit(project(), [{"id": "13", "field": "drive", "value": 1}])
        original = ci.encoded(overlay)
        run = simulate(overlay, [{"t_ns": 0, "drives": {"12": 0}},
                                 {"t_ns": 1000, "drives": {"12": 0, "13": "X"}},
                                 {"t_ns": 2000, "drives": {}}])
        self.assertEqual(pairs(run), [(0, 1), ("X", "X"), ("X", 1)])
        self.assertEqual(ci.encoded(overlay), original)

    def test_input_bounds_and_reproducible_evidence(self):
        doc = project()
        for stream in ([], [{"t_ns": -1, "drives": {}}], [{"t_ns": True, "drives": {}}],
                       [{"t_ns": 0, "drives": {"21": 0}}], [{"t_ns": 0, "drives": {"11": True}}],
                       [{"t_ns": 0, "drives": {"11": 2}}], [{"t_ns": 0, "drives": {}}]*4097):
            with self.subTest(count=len(stream)), self.assertRaises(ValueError):
                simulate(doc, stream)
        self.assertEqual(ci.encoded(evidence()), ci.encoded(evidence()))


if __name__ == "__main__":
    if "--evidence" in sys.argv:
        parser = argparse.ArgumentParser()
        parser.add_argument("--evidence", type=Path, required=True)
        args = parser.parse_args()
        report = evidence()
        ci.save(report, args.evidence)
        print(ci.digest(ci.encoded(report)))
    else:
        unittest.main()
