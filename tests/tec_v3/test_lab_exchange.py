import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import lab_exchange as lab
from inspect_corpus import inspect, EXTENDED_DOMAINS


SIMPLE_VCD = b"""$timescale 1 ns $end
$scope module fixture $end
$var wire 1 ! done $end
$upscope $end
$enddefinitions $end
#0
x!
#1
1!
#2
z!
"""


class SharedExchangeTest(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.d=Path(self.tmp.name)

    def test_analog_trace_uses_previous_voltage_adapter(self):
        src=self.d/"voltage.csv"
        src.write_bytes(b"t_ms,x_mv,y_V\n0,1,\n1,2,1\n2,3,\n")
        dest=self.d/"normalized.tsv"
        report=lab.trace_action(src,dest)
        self.assertEqual(report["kind"],"analog-voltage")
        self.assertEqual(report["summary"]["channels"]["y"]["missing_samples"],2)
        self.assertEqual(lab.trace_action(dest)["summary"]["sample_count"],3)
        with self.assertRaises(FileExistsError):
            lab.trace_action(src,dest)

    def test_digital_trace_never_enters_the_voltage_adapter(self):
        src=self.d/"logic.vcd"
        src.write_bytes(SIMPLE_VCD)
        dest=self.d/"states.csv"
        result=lab.trace_action(src,dest)
        self.assertEqual(result["kind"],"digital-four-state")
        self.assertEqual(lab.trace_action(dest)["kind"],"digital-four-state")
        self.assertIn(b"x",dest.read_bytes().lower())
        self.assertIn(b"z",dest.read_bytes().lower())
        with self.assertRaises(ValueError):
            lab.trace_action(src,self.d/"bad.tsv")

    def test_slx_trace_roundtrip_keeps_declared_current_units(self):
        source=self.d/"sim.json"
        source.write_text(json.dumps({"ok":True,"status":"simulated","sampleCount":3,
                                      "time":[0,.1,.2],"primarySignal":[0,.25,.5]}),encoding="utf-8")
        csv_source=self.d/"current.csv"
        report=lab.slx_trace_action(source,csv_source,"A","out",None)
        self.assertTrue(report["comparison"]["same_value_bits"])
        tsv_copy=self.d/"current.tsv"
        reread=lab.trace_action(csv_source,tsv_copy)
        self.assertEqual(reread["kind"],"slx-declared-unit")
        self.assertEqual(lab.trace_action(tsv_copy)["summary"]["unit"],"A")
        self.assertEqual(reread["summary"]["sample_count"],3)

    def test_importer_profiles_keep_distinct_scopes(self):
        selected=("proteus_verified","inventory","academic","f3d_crosscheck")
        with patch("inspect_corpus.load_domain",side_effect=lambda key,*_:{key:True}) as mocked:
            out=inspect(self.d,selected)
        self.assertEqual(list(out["domains"]),["inventory","academic","proteus_verified","f3d_crosscheck"])
        self.assertEqual(mocked.call_count,4)
        self.assertIn("academic",EXTENDED_DOMAINS)

    def test_shared_cli_preserves_originals_and_output_ownership(self):
        src=self.d/"v.csv"
        src.write_bytes(b"time_s,x_V\n0,1\n1,2\n")
        original=src.read_bytes()
        dest=self.d/"both.csv"
        with self.assertRaises(SystemExit):
            lab.main(["trace",str(src),"--report",str(dest),"--normalize",str(dest)])
        self.assertFalse(dest.exists())
        self.assertEqual(src.read_bytes(),original)


if __name__=="__main__":
    unittest.main()
