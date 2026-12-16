import json
import math
import os
from pathlib import Path
import tempfile
import unittest
import fftw_adapter as f
import lab_exchange as lab

class FftwTest(unittest.TestCase):
    def test_reject_invalid(self):
        for x in ([1,2,3],[1,2,float("nan"),4],[True,2,3,4]):
            with self.assertRaises(ValueError):
                f.validate({"kind":"real_spectrum","samples":x,"sample_rate_hz":1000})
        with self.assertRaises(ValueError):
            f.validate({"kind":"real_spectrum","samples":[1,2,3,4],"sample_rate_hz":0})

    @unittest.skipUnless(Path(os.environ.get("LAB_PYFFTW_DIR",f.DEFAULT)).is_dir(),"optional FFTW unavailable")
    def test_real_sine_through_exchange(self):
        n=128
        x=[0.25+2.5*math.sin(2*math.pi*8*i/n) for i in range(n)]
        with tempfile.TemporaryDirectory() as directory:
            p=Path(directory)/"input.json"
            p.write_text(json.dumps({"kind":"real_spectrum","samples":x,"sample_rate_hz":1024}),encoding="utf-8")
            r=lab.model_action("dsp",p)["result"]
        self.assertTrue(r["ok"])
        self.assertEqual(r["peak_frequency_hz"],64)
        self.assertAlmostEqual(r["peak_amplitude"],2.5,places=11)
        self.assertAlmostEqual(r["amplitude_peak"][0],0.25,places=11)
        self.assertLess(r["max_complex_error_vs_numpy"],1e-9)

if __name__=="__main__": unittest.main()

