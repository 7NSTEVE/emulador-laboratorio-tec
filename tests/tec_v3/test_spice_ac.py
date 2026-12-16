from copy import deepcopy
import math
from pathlib import Path
import unittest

from spice_ac import analyze, export, parse

FIXTURE = Path(__file__).resolve().parent / "fixtures" / "spice" / "pasa-bajos.cir"


class SpiceAcTest(unittest.TestCase):
    def test_41_points_match_complex_rc_independently(self):
        rows=list(analyze(parse(FIXTURE.read_bytes()),"out"))
        self.assertEqual(len(rows),41)
        with self.subTest(last=rows[-1]["frequency_Hz"]):
            self.assertAlmostEqual(rows[-1]["frequency_Hz"],100000)
        for r in rows:
            x=1/(1+2j*math.pi*r["frequency_Hz"]*1000*1e-7)
            self.assertAlmostEqual(r["real_V"],x.real,places=13)
            self.assertAlmostEqual(r["imag_V"],x.imag,places=13)

    def test_capacitor_edit_reimports_and_moves_corner(self):
        init=parse(FIXTURE.read_bytes())
        changed=deepcopy(init)
        changed["parts"][2]["value"]*=2
        back=parse(export(changed))
        self.assertAlmostEqual(back["parts"][2]["value"],2e-7)
        a=list(analyze(init,"out"))
        b=list(analyze(back,"out"))
        self.assertTrue(all(x["frequency_Hz"]==y["frequency_Hz"] and
                            x["amplitude_V"]>y["amplitude_V"] for x,y in zip(a,b)))

    def test_unsupported_and_singular_fail_closed(self):
        for fragment in (b".include x\n", b".subckt foo\n", b".control\n", b"C2 in out 0\n"):
            with self.subTest(fragment=fragment):
                with self.assertRaises(ValueError):
                    parse(FIXTURE.read_bytes().replace(b".end",fragment+b".end"))
        source=b"floating\nV1 in 0 AC 1\nR1 a b 1k\n.ac lin 2 10 100\n.end\n"
        with self.assertRaisesRegex(ValueError,"singular"):
            list(analyze(parse(source),"a"))

    def test_voltage_source_phase_and_lin(self):
        source=b"phase\nV1 in 0 AC 2 90\nR1 in 0 1k\n.ac lin 3 10 30\n.end\n"
        rows=list(analyze(parse(source),"in"))
        self.assertEqual([r["frequency_Hz"] for r in rows],[10,20,30])
        self.assertTrue(all(abs(r["real_V"])<1e-12 and abs(r["imag_V"]-2)<1e-12 for r in rows))
