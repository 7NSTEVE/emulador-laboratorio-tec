import json
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import lab_mcp_server as server

class ExternalMcpTest(unittest.TestCase):
    def test_list_and_no_live_redirection(self):
        class Live:
            def is_connected(self): return True
            def rpc(self, method, params=None):
                if method == "tools/list": return {"result":{"tools":[]}}
                raise AssertionError("Independent analysis routed to live bench")
        live = Live()
        result = server.handle_rpc(None, live, {"id":1,"method":"tools/list"})
        self.assertIn("external_devsim_plate", {t["name"] for t in result["result"]["tools"]})
        with patch.object(server, "_external_backend", return_value={"ok":True,"domain":"tcad"}) as backend:
            response = server.handle_rpc(None,live,{"id":2,"method":"tools/call","params":{"name":"external_devsim_plate","arguments":{}}})
        self.assertFalse(response["result"]["isError"])
        backend.assert_called_once()

    def test_reject_extra_parameters(self):
        with self.assertRaises(ValueError):
            server._external_backend("external_devsim_plate", {"kind":"unexpected"})

    def test_false_result_is_error(self):
        with patch.object(server, "_external_backend", return_value={"ok":False,"domain":"embedded"}):
            response = server.handle_rpc(None,None,{"id":3,"method":"tools/call","params":{"name":"external_renode_thumb","arguments":{}}})
        self.assertTrue(response["result"]["isError"])

    def test_real_devsim_via_stdio(self):
        if not Path(r"D:\DevTools\DEVSIM\2.13.0").is_dir():
            self.skipTest("DEVSIM optional dependency unavailable")
        messages = [
            {"jsonrpc":"2.0","id":1,"method":"tools/list"},
            {"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"external_devsim_plate","arguments":{
                "length_m":1e-6,"area_m2":1e-4,"relative_permittivity":3.9,"voltage_V":5}}},
            {"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"external_renode_thumb","arguments":{"halfwords":["quit"],"steps":1}}}
        ]
        proc = subprocess.run([sys.executable,"-B",str(ROOT/"tools"/"lab_mcp_server.py"),"--headless"],
            input="\n".join(map(json.dumps,messages))+"\n",capture_output=True,text=True,encoding="utf-8",timeout=90)
        self.assertEqual(proc.returncode,0,proc.stderr)
        rows = [json.loads(row) for row in proc.stdout.splitlines()]
        self.assertEqual(len(rows),3)
        self.assertFalse(rows[1]["result"]["isError"],rows[1])
        data=json.loads(rows[1]["result"]["content"][0]["text"])
        self.assertAlmostEqual(data["result"]["charge_left_C"],1.726566623496e-8,places=18)
        self.assertTrue(rows[2]["result"]["isError"])

if __name__ == "__main__":
    unittest.main()

