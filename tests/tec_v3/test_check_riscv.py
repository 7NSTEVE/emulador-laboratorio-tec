"""Cross-check two fixed assembly kernels via the native lab_cli, never corpus code."""
from copy import deepcopy
import unittest
from unittest import mock

import check_riscv as rv


class RiscvOracle(unittest.TestCase):
    def test_exact_sequences_and_low_word(self):
        self.assertEqual([rv.fib(n) for n in range(10)], [0, 1, 1, 2, 3, 5, 8, 13, 21, 34])
        self.assertEqual(rv.signed32(2**31), -2**31)
        self.assertEqual(rv.signed32(2**32 + 9), 9)
        self.assertEqual(rv.signed32(2**32 - 1), -1)

    def test_no_external_programs_or_arbitrary_operands(self):
        with mock.patch.object(rv.subprocess, "run") as launch:
            for name, arg in [("file.asm", 7), ("fib", "7"), ("fib", -1),
                              ("factorial", 35), ("fib", True)]:
                with self.subTest(name=name, arg=arg), self.assertRaises(ValueError):
                    rv.simulate(name, arg)
            launch.assert_not_called()


@unittest.skipUnless(rv.CLI.is_file(), "build lab_cli to exercise native RISC-V")
class RiscvNative(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.results = {key: rv.simulate(*key) for key in rv.CASES}

    def test_complete_native_matrix(self):
        expected = [0, 1, 13, 17711, 1, 1, 24, 1932053504, -288522240, 0]
        reports = [rv.verify(*key, data) for key, data in self.results.items()]
        self.assertEqual([r["observedA0"] for r in reports], expected)
        self.assertTrue(all(r["registersChecked"] == 32 and r["windowChecked"] == 16
                            for r in reports))

    def test_detect_broken_call_or_stop_even_when_a0_is_correct(self):
        for field, value in (("pc", rv.BASE), ("halted", False), ("faulted", True),
                             ("console", ""), ("instructions", 53), ("cycles", 62)):
            data = deepcopy(self.results["fib", 7])
            data[field] = value
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, field):
                rv.verify("fib", 7, data)

    def test_detect_corrupt_register_or_stack_result(self):
        for name in ("a0", "ra", "zero", "sp", "t3", "s11"):
            data = deepcopy(self.results["factorial", 4])
            data["regs"][name] += 1
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, f"regs.{name}"):
                rv.verify("factorial", 4, data)

    def test_detect_pipeline_and_timing_faults(self):
        for field, value in (("WB", "bad"), ("cycle", -1), ("hazard", "NONE")):
            data = deepcopy(self.results["factorial", 4])
            row = next(p for p in data["pipeline"] if p["hazard"] == "LOAD_USE_STALL")
            row[field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                rv.verify("factorial", 4, data)


if __name__ == "__main__":
    unittest.main()
