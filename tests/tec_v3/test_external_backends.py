import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import devsim_adapter
import lab_exchange
import renode_adapter


class ExternalBackends(unittest.TestCase):
    def test_devsim_route_validates_before_subprocess(self):
        with self.assertRaises(ValueError):
            devsim_adapter.evaluate({"kind":"parallel_plate_1d","length_m":0})

    def test_devsim_route_uses_adapter(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/"request.json"
            p.write_text(json.dumps({"kind":"parallel_plate_1d"}),encoding="utf-8")
            with patch("devsim_adapter.evaluate",return_value={"ok":True,"backend":"DEVSIM"}) as call:
                r=lab_exchange.model_action("tcad",p)
            call.assert_called_once()
            self.assertEqual(r["result"]["backend"],"DEVSIM")

    def test_renode_rejects_injected_commands_and_unbounded_steps(self):
        with self.assertRaises(ValueError):
            renode_adapter.evaluate({"kind":"stm32f4_thumb","halfwords":["quit"],"steps":1})
        with self.assertRaises(ValueError):
            renode_adapter.evaluate({"kind":"stm32f4_thumb","halfwords":[0x202a],"steps":100000})

    def test_renode_result_and_command_generation(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe=Path(tmp)/"renode.exe"
            exe.touch()
            result=subprocess.CompletedProcess([],0,"0x20000006\n0x2b\nRenode is quitting\n","")
            with patch.dict("os.environ",{"LAB_RENODE_EXE":str(exe)}), patch("renode_adapter.subprocess.run",return_value=result) as run:
                r=renode_adapter.evaluate({"kind":"stm32f4_thumb","halfwords":[8234,8449,6208],"steps":3,"expected_r0":43})
            self.assertTrue(r["ok"])
            self.assertEqual(r["r0"],43)
            self.assertIn("0xe7fe1840",run.call_args.args[0][-1])

if __name__=="__main__":
    unittest.main()

