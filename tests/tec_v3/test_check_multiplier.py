"""End-to-end Icarus test with fault injection on the in-memory trace only."""
from copy import deepcopy
import shutil
import unittest

import check_multiplier as check
from digital_projects import _vcd


@unittest.skipUnless(shutil.which("iverilog") and shutil.which("vvp"), "Icarus Verilog required")
class FiniteMultiplier(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.trace = _vcd(check.simulate().decode("ascii"))
        cls.symbols = {s["path"][-1]: s["symbol"] for s in cls.trace["signals"]}

    def change(self, ps, name, bits):
        trace = deepcopy(self.trace)
        event = next(e for e in trace["changes"] if e[:2] == [ps, self.symbols[name]])
        event[2] = bits
        return trace

    def test_five_unsigned_products_and_full_handshake(self):
        report = check.verify(self.trace)
        self.assertEqual(report["cycles"], 172)
        self.assertEqual(report["ignoredBusyRequests"], 5)
        vectors = report["vectors"]
        self.assertEqual([v["doneCycle"] for v in vectors], [35, 69, 103, 137, 171])
        self.assertEqual([v["doneCycle"] - v["acceptedCycle"] for v in vectors], [32] * 5)
        self.assertEqual([int(v["observed"]) for v in vectors],
                         [6, 0xFFFFFFFE00000001, 0, 1 << 32, 847278631475871840])

    def test_reject_wrong_arithmetic_even_with_valid_done(self):
        with self.assertRaisesRegex(ValueError, "cycle 69: product"):
            check.verify(self.change(685000, "product", "1"))  # loses the upper 32 bits

    def test_reject_wrong_handshake_and_unknown_data(self):
        for ps, name, bits in [(345000, "done", "0"), (355000, "done", "1"),
                               (25000, "busy", "0"), (40000, "start", "0"),
                               (345000, "product", "x"), (685000, "done", "z")]:
            with self.subTest(ps=ps, name=name), self.assertRaisesRegex(ValueError, name):
                check.verify(self.change(ps, name, bits))

    def test_reject_shortened_or_off_clock_trace(self):
        short = deepcopy(self.trace)
        short["lastTick"] = 100000
        with self.assertRaisesRegex(ValueError, "duration"):
            check.verify(short)
        early = deepcopy(self.trace)
        next(e for e in early["changes"] if e[0] == 345000)[0] -= 1
        with self.assertRaisesRegex(ValueError, "off-clock"):
            check.verify(early)
        # Even a trace with all five products must show the final done going low.
        short["lastTick"] = self.trace["lastTick"]
        short["changes"] = [e for e in short["changes"] if e[0] < 1715000]
        with self.assertRaisesRegex(ValueError, "incomplete clock"):
            check.verify(short)


if __name__ == "__main__":
    unittest.main()
