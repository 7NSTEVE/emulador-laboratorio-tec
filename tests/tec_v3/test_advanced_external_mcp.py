import json, os, subprocess, sys, unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/"tools"/"tec_v3"))
import openems_adapter as em
import modelica_adapter as om

class AdvancedExternalMcp(unittest.TestCase):
 def test_validation(self):
  with self.assertRaises(ValueError):em.validate({"kind":"wr42_te10","frequency_hz":1e9})
  with self.assertRaises(ValueError):om.validate({"kind":"first_order_decay","tau_s":0,"initial":5,"stop_s":.05})
 @unittest.skipUnless(os.environ.get("LAB_TEST_ADVANCED_BACKENDS")=="1","opt-in external solver execution")
 def test_real_mcp(self):
  calls=[("external_simavr_add",{"a":250,"b":17}),("external_sigrok_uart",{k:v for k,v in json.loads((ROOT/"evidencias/sigrok_wsl/request.json").read_text()).items() if k!="kind"}),("external_verilator_adder",{"width":8,"a":250,"b":17}),("external_openems_waveguide",{"frequency_hz":24e9}),("external_modelica_decay",{"tau_s":.01,"initial":5,"stop_s":.05})]
  req=[{"jsonrpc":"2.0","id":1,"method":"tools/list"}]
  req.extend({"jsonrpc":"2.0","id":i,"method":"tools/call","params":{"name":name,"arguments":args}} for i,(name,args) in enumerate(calls,2))
  p=subprocess.run([sys.executable,"-B",str(ROOT/"tools/lab_mcp_server.py"),"--headless"],input="\n".join(map(json.dumps,req))+"\n",capture_output=True,text=True,encoding="utf-8",timeout=540)
  self.assertEqual(p.returncode,0,p.stderr)
  rows={r["id"]:r["result"] for r in map(json.loads,p.stdout.splitlines())}
  names={t["name"] for t in rows[1]["tools"]}
  out=[]
  for i,(name,_) in enumerate(calls,2):
   self.assertIn(name,names)
   self.assertFalse(rows[i]["isError"],rows[i])
   out.append({"name":name,"result":json.loads(rows[i]["content"][0]["text"])})
  self.assertEqual(out[0]["result"]["result"]["value"],11)
  self.assertEqual(out[1]["result"]["result"]["bytes"],[85,166])
  self.assertEqual(out[2]["result"]["result"]["sum"],267)
  self.assertLess(out[3]["result"]["result"]["relative_impedance_error"],.12)
  self.assertLess(out[4]["result"]["result"]["absolute_error"],1e-6)
  with (ROOT/"evidencias/advanced_external_mcp_20261213.json").open("x",encoding="utf-8") as f:json.dump(out,f,indent=2)
if __name__=="__main__":unittest.main()

