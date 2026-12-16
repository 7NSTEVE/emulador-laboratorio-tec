"""Native ATmega328P regression. Never read or execute a recovered firmware."""
from copy import deepcopy
import unittest

import check_avr as avr


class HexRecords(unittest.TestCase):
    def test_checksum_contiguity_and_eof(self):
        valid = b":020000000000FE\n:00000001FF\n"
        self.assertEqual(avr.image_size(valid), 2)
        for invalid in (valid.replace(b"FE", b"FF"), valid.splitlines()[0],
                        valid + valid, valid.replace(b"00000000FE", b"01000000FD")):
            with self.subTest(data=invalid), self.assertRaises(ValueError):
                avr.image_size(invalid)


@unittest.skipUnless(avr.CLI.is_file() and avr.toolchain(), "requires installed AVR GCC and built lab_cli")
class UnoTimerUart(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        _, cls.hex, cls.samples, cls.thresholds = avr.simulate()

    def test_four_overflows_pin_and_bytes(self):
        rows = avr.verify(self.hex, self.samples, self.thresholds)["samples"]
        self.assertEqual([row["interrupts"] for row in rows], [0, 0, 1, 1, 2, 2, 3, 3, 4])
        self.assertEqual([row["d13"] for row in rows], [False, False, True, True, False,
                                                       False, True, True, False])
        self.assertEqual(rows[-1]["uart"], "HLHL")

    def test_irq_entry_charged_against_step_budget(self):
        # Each snapshot ends in a two-cycle idle RJMP, well outside the ISR.
        # Regresses the old 4-cycle overrun per IRQ, not instruction rounding.
        report = avr.verify(self.hex, self.samples, self.thresholds)
        for row in report["samples"]:
            with self.subTest(us=row["us"]):
                self.assertIn(row["excessCycles"], (0, 1))
        self.assertTrue(report["cycleBudgetMatch"])

    def test_timer_keeps_ticking_during_irq_entry(self):
        first, fourth = self.thresholds
        self.assertLessEqual(abs((fourth - first) - 3 * 65536), 1)
        with self.assertRaisesRegex(ValueError, "IRQ threshold separation"):
            avr.verify(self.hex, self.samples, [first, fourth + 12])

    def test_reject_clock_disconnected_from_cycles(self):
        samples = deepcopy(self.samples)
        samples[-1]["simTimeSec"] += 1 / avr.CLOCK
        with self.assertRaisesRegex(ValueError, "CPU time"):
            avr.verify(self.hex, samples, self.thresholds)

    def test_detect_legacy_irq_drift(self):
        samples = deepcopy(self.samples)
        samples[-1]["avr"]["cycles"] = 262416
        self.assertFalse(avr.verify(self.hex, samples, self.thresholds)["cycleBudgetMatch"])

    def test_reject_bad_pin_timer_and_serial(self):
        for field in ("D13", "interruptCount", "UART", "unknownOpcodeCount"):
            samples = deepcopy(self.samples)
            last = samples[-1]
            if field == "D13":
                next(p for p in last["pins"] if p["index"] == 13)["digitalHigh"] = True
            elif field == "UART":
                last["actuators"]["serialLog"] = "HLH"
            else:
                last["avr"][field] += 1
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, field):
                avr.verify(self.hex, samples, self.thresholds)


if __name__ == "__main__":
    unittest.main()
