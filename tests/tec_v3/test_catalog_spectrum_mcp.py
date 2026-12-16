import json
import math
from pathlib import Path
import subprocess
import sys
import unittest
import os

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/"tools"/"tec_v3"))
import fritzing_adapter as f
import fftw_adapter as fft

class CatalogSpectrumMcpTest(unittest.TestCase):
    def test_reject_escape(self):
        for part in ("../resistor.fzp","core/../resistor.fzp","core\\resistor.fzp","C:/resistor.fzp"):
            with self.assertRaises(ValueError): f.read_part(part)

    def test_stdio(self):
        requests=[{"jsonrpc":"2.0","id":1,"method":"tools/list"}]
        expected={}
        def call(name,args,ok):
            rid=len(requests)+1
            requests.append({"jsonrpc":"2.0","id":rid,"method":"tools/call","params":{"name":name,"arguments":args}})
            expected[rid]=ok
        if Path(os.environ.get("LAB_FRITZING_PARTS_DIR",f.DEFAULT)).is_dir():
            call("external_fritzing_part",{"part":"core/resistor.fzp"},True)
        if Path(os.environ.get("LAB_PYFFTW_DIR",fft.DEFAULT)).is_dir():
            call("external_fftw_spectrum",{"samples":[2*math.sin(2*math.pi*i/8) for i in range(32)],"sample_rate_hz":800},True)
        call("external_fritzing_part",{"part":"../resistor.fzp"},False)
        call("external_fftw_spectrum",{"samples":[1,2,3,4],"sample_rate_hz":0},False)
        r=subprocess.run([sys.executable,"-B",str(ROOT/"tools"/"lab_mcp_server.py"),"--headless"],
            input="\n".join(map(json.dumps,requests))+"\n",capture_output=True,text=True,encoding="utf-8",timeout=100)
        self.assertEqual(r.returncode,0,r.stderr)
        rows={row["id"]:row["result"] for row in map(json.loads,r.stdout.splitlines())}
        names={t["name"] for t in rows[1]["tools"]}
        self.assertTrue({"external_fritzing_part","external_fftw_spectrum"} <= names)
        for req in requests[1:]:
            rid=req["id"]
            res=rows[rid]
            self.assertEqual(not res["isError"],expected[rid],res)
            if expected[rid]:
                p=json.loads(res["content"][0]["text"])
                if req["params"]["name"]=="external_fritzing_part":
                    self.assertEqual(p["part"]["module_id"],"ResistorModuleID")
                    self.assertEqual(len(p["part"]["connectors"]),2)
                else:
                    self.assertAlmostEqual(p["result"]["peak_frequency_hz"],100)
                    self.assertAlmostEqual(p["result"]["peak_amplitude"],2)

if __name__=="__main__": unittest.main()

