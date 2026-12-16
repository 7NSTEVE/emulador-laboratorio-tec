from pathlib import Path
import math
import unittest

from touchstone_subset import export_ri, metrics, parse, renormalize

SOURCE=Path(__file__).resolve().parent/"fixtures"/"cargas.s1p"


class TouchstoneTest(unittest.TestCase):
    def test_four_fixture_loads(self):
        p=parse(SOURCE.read_bytes())
        a,b,c,d=metrics(p)
        self.assertEqual(a["impedance_ohm"],{"re":50.,"im":0.})
        self.assertEqual(a["vswr"],1.)
        self.assertIsNone(a["return_loss_dB"])
        self.assertAlmostEqual(b["impedance_ohm"]["re"],75.)
        self.assertAlmostEqual(b["vswr"],1.5)
        self.assertAlmostEqual(b["reflected_power_fraction"],0.04)
        self.assertIsNone(c["impedance_ohm"])
        self.assertIsNone(c["vswr"])
        self.assertEqual(d["impedance_ohm"],{"re":0.,"im":0.})

    def test_input_encodings_and_normalized_roundtrip(self):
        ma=parse(b"# GHz s ma r 75\n0.1 0.5 90\n")
        db=parse(f"# MHz S DB R 75\n100 {20*math.log10(.5)} 90\n".encode())
        self.assertEqual(ma["rows"][0]["frequency_Hz"],db["rows"][0]["frequency_Hz"])
        self.assertAlmostEqual(ma["rows"][0]["s11_im"],db["rows"][0]["s11_im"])
        self.assertEqual(parse(export_ri(ma))["rows"],ma["rows"])

    def test_renormalization_preserves_loads_and_roundtrips(self):
        a=parse(SOURCE.read_bytes())
        b=renormalize(a,75)
        self.assertEqual(a["reference_ohm"],50)
        self.assertEqual(b["reference_ohm"],75)
        self.assertAlmostEqual(b["rows"][0]["s11_re"],-.2)
        self.assertAlmostEqual(b["rows"][1]["s11_re"],0)
        self.assertEqual(b["rows"][2]["s11_re"],1.)
        self.assertEqual(b["rows"][3]["s11_re"],-1.)
        for key,z in [(0,50),(1,75),(3,0)]:
            self.assertAlmostEqual(list(metrics(b))[key]["impedance_ohm"]["re"],z)
        self.assertEqual(parse(export_ri(b))["rows"],b["rows"])

    def test_reject_off_profile_and_bad_data(self):
        for data in (b"# MHz z ri r 50\n1 0 1",b"# MHz s ri r 50\n1 0 0\n1 0 1",
                     b"# x s ri r 50\n1 0 0",b"1 0 0",b"[Version] 2.0\n",
                     b"# MHz s ri r 50\n1 nan 0",b"# MHz s ma r 50\n1 -.1 0"):
            with self.subTest(data=data),self.assertRaises(ValueError):
                parse(data)
