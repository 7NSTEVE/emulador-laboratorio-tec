import sys
from pathlib import Path
import unittest
from unittest.mock import patch
import json
import subprocess

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/"tools"))
sys.path.insert(0,str(ROOT/"tools"/"tec_v3"))
import lab_mcp_server as mcp
import verilator_adapter as v

class VerilatorAdapterTest(unittest.TestCase):
    def test_width_validation(self):
        self.assertEqual(v.validate({"kind":"unsigned_adder","width":8,"a":250,"b":17})["width"],8)
        for w,a,b in [(0,0,0),(33,0,0),(8,256,0),(8,-1,0),(8,True,0)]:
            with self.assertRaises(ValueError):v.validate({"kind":"unsigned_adder","width":w,"a":a,"b":b})

    def test_mcp_listing_and_route(self):
        names={t["name"] for t in mcp.handle_rpc(None,None,{"id":1,"method":"tools/list"})["result"]["tools"]}
        self.assertIn("external_verilator_adder",names)
        with patch.object(mcp,"_external_backend",return_value={"ok":True,"domain":"hdl"}) as backend:
            r=mcp.handle_rpc(None,None,{"id":2,"method":"tools/call","params":{"name":"external_verilator_adder","arguments":{"width":8,"a":250,"b":17}}})
        self.assertFalse(r["result"]["isError"])
        backend.assert_called_once()

if __name__=="__main__":unittest.main()

