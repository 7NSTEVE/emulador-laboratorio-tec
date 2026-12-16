"""Four-state round trips and interoperability with the independent HDL fixture."""
import csv
import io
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import capture_csv
import check_multiplier
import vcd_states as states


WAVE = b"""$timescale 10 ps $end
$scope module lab $end
$var wire 1 ! done $end
$var wire 4 ? data [3:0] $end
$scope module shadow $end
$var wire 4 ? mirror [3:0] $end
$upscope $end
$upscope $end
$enddefinitions $end
#0 x! bz ?
#3 0! bx1 ?
#5 1! 0! b1 ?
#7 z!
#8 1!
#9007199254740993 b0101 ?
#9007199254740995
"""


class StateTable(unittest.TestCase):
    def setUp(self):
        self.trace = states.parse(WAVE)
        self.table = states.export_csv(self.trace)

    def test_x_z_aliases_initial_absence_and_exact_integer_time(self):
        self.assertEqual(states.parse_csv(self.table), self.trace)
        rows = list(csv.reader(io.StringIO(self.table.decode().split("\n", 1)[1])))
        self.assertEqual(rows[0][4:], ["q0:lab.done", "q1:lab.data[3:0]", "q2:lab.shadow.mirror[3:0]"])
        self.assertEqual(rows[1][-3:], ["bX", "", ""])
        self.assertEqual(rows[2][-3:], ["bX", "bZZZZ", "bZZZZ"])
        self.assertEqual(rows[4][-3:], ["b0", "bXXX1", "bXXX1"])
        self.assertEqual(rows[7][-3:], ["b0", "b0001", "b0001"])
        self.assertEqual(rows[-1][1], "90071992547409930000")
        self.assertEqual(states.measure(self.trace)["endFs"], 90071992547409950000)

    def test_same_tick_pulse_kept_unknown_to_one_is_not_a_rising_edge(self):
        restored = states.parse_csv(self.table)
        self.assertEqual([e for e in restored["changes"] if e[0] == 5],
                         [[5, "!", "1"], [5, "!", "0"], [5, "?", "1"]])
        m = states.measure(restored)
        self.assertEqual((m["events"], m["eventTicks"], m["aliases"]), (10, 6, 1))
        self.assertEqual((m["xEvents"], m["zEvents"]), (2, 2))
        self.assertEqual((m["scalarRisingEdges"], m["scalarFallingEdges"]), (1, 1))

    def test_reject_bad_time_alias_crosscheck_value_or_truncation(self):
        for bad in (self.table.replace(b"3,30000,", b"3,29999,"),
                    self.table.replace(b"bZZZZ,bZZZZ", b"bZZZZ,b0000"),
                    self.table.replace(b"q1,bx1", b"q2,bx1"),
                    self.table.replace(b"q1,bx1", b"q1,b001"),
                    self.table.rsplit(b"\n", 2)[0]):
            with self.assertRaises(ValueError):
                states.parse_csv(bad)

    def test_wrong_units_width_and_time_order(self):
        for bad in (WAVE.replace(b"10 ps", b"3 ps"), WAVE.split(b"\n", 1)[1],
                    WAVE.replace(b"4 ? mirror", b"3 ? mirror"),
                    WAVE.replace(b"#7", b"#4"), WAVE.replace(b"bx1", b"bx1111")):
            with self.assertRaises(ValueError):
                states.parse(bad)

    def test_analog_and_digital_tables_are_not_interchangeable(self):
        with self.assertRaises(ValueError):
            capture_csv.parse(self.table)
        with self.assertRaises(ValueError):
            states.parse_csv(b"time_s,a_v\n0,1\n1,2\n")

    def test_expansion_limit(self):
        with mock.patch.object(states, "MAX_TABLE", len(self.table) - 1):
            with self.assertRaisesRegex(ValueError, "size limit"):
                states.export_csv(self.trace)
            with self.assertRaisesRegex(ValueError, "size limit"):
                states.parse_csv(self.table)

    def test_cli_reopens_all_events_beyond_preview_limit(self):
        # The application preview caps one channel at 4096 changes. The full
        # exchange must retain that channel's next change and its exact time.
        late_tick = 9_007_199_254_740_993
        ticks = [*range(4096), late_tick]
        rows = [
            "$timescale 10 ps $end",
            "$scope module lab $end",
            "$var wire 1 ! clk $end",
            "$var wire 4 ? data [3:0] $end",
            *(f"$var wire 1 {i} idle{i} $end" for i in range(5)),
            "$scope module shadow $end",
            "$var wire 4 ? mirror [3:0] $end",
            "$upscope $end",
            "$upscope $end",
            "$enddefinitions $end",
        ]
        for i, tick in enumerate(ticks):
            rows.extend((f"#{tick}", f"{i % 2}!"))
            if i == 0:
                rows.append("b10xz ?")
            elif i == len(ticks) - 1:
                rows.append("bxz10 ?")
        rows.append(f"#{late_tick + 2}")  # Duration can exceed the final event.

        def run(*args):
            result = subprocess.run([sys.executable, "-B", states.__file__, *args],
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            return json.loads(result.stdout)

        with tempfile.TemporaryDirectory(prefix="tec_vcd_states_") as temp:
            source = Path(temp) / "capture.vcd"
            archive = Path(temp) / "capture.csv"
            source.write_bytes(("\n".join(rows) + "\n").encode("ascii"))
            before = run(source, "--output", archive)
            # Reopen the archive in a fresh process, without the source file.
            source.unlink()
            after = run(archive)
            restored = states.parse_csv(archive.read_bytes())

        self.assertEqual(after, before)
        self.assertEqual(after, {
            "schema": states.SCHEMA, "signals": 8, "aliases": 1,
            "events": 4099, "eventTicks": 4097, "timescaleFs": 10_000,
            "endFs": (late_tick + 2) * 10_000, "xEvents": 2, "zEvents": 2,
            "scalarRisingEdges": 2048, "scalarFallingEdges": 2048,
        })
        self.assertEqual([event for event in restored["changes"] if event[1] == "!"],
                         [[tick, "!", str(i % 2)] for i, tick in enumerate(ticks)])
        self.assertEqual([event for event in restored["changes"] if event[1] == "?"],
                         [[0, "?", "10xz"], [late_tick, "?", "xz10"]])
        self.assertEqual(restored["changes"][-2:], [[late_tick, "!", "0"], [late_tick, "?", "xz10"]])
        self.assertEqual(restored["signals"][-1]["path"], ["lab", "shadow", "mirror"])

    @unittest.skipUnless(shutil.which("iverilog") and shutil.which("vvp"), "requires Icarus")
    def test_reimport_preserves_every_multiplier_handshake(self):
        trace = states.parse(check_multiplier.simulate())
        restored = states.parse_csv(states.export_csv(trace))
        self.assertEqual(trace, restored)
        before = check_multiplier.verify(trace)
        after = check_multiplier.verify(restored)
        self.assertEqual(before, after)
        self.assertEqual([v["doneCycle"] for v in after["vectors"]], [35, 69, 103, 137, 171])
        self.assertEqual(after["cycles"], 172)


if __name__ == "__main__":
    unittest.main()
