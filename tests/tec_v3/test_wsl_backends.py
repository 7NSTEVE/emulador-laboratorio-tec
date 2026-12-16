import json, os, subprocess, sys, unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/"tools"/"tec_v3"))
import simavr_adapter as avr
import sigrok_adapter as sigrok

class WslBackendsTest(unittest.TestCase):
    def test_validate(self):
        with self.assertRaises(ValueError): avr.validate({"kind":"avr_add","a":256,"b":1})
        with self.assertRaises(ValueError): sigrok.validate({"kind":"uart_8n1","samples":[1]*16,"baudrate":9600,"sample_rate_hz":1000})
        self.assertEqual(avr.validate({"kind":"avr_add","a":250,"b":17})["expected"],11)
    @unittest.skipUnless(os.environ.get("LAB_TEST_WSL_BACKENDS")=="1","opt-in installed WSL integration")
    def test_real_mcp(self):
        requests=[{"jsonrpc":"2.0","id":1,"method":"tools/list"}]
        cases=[("external_simavr_add",{"a":250,"b":17}),
               ("external_sigrok_uart",{k:v for k,v in json.loads((ROOT/"evidencias/sigrok_wsl/request.json").read_text()).items() if k!="kind"}),
               ("external_verilator_adder",{"width":8,"a":250,"b":17}),
               ("external_renode_thumb",{"halfwords":[8234,8449,6208,59390],"steps":3,"expected_r0":43})]
        for i,(name,args) in enumerate(cases,2):
            requests.append({"jsonrpc":"2.0","id":i,"method":"tools/call","params":{"name":name,"arguments":args}})
        run=subprocess.run([sys.executable,"-B",str(ROOT/"tools/lab_mcp_server.py"),"--headless"],input="\n".join(map(json.dumps,requests))+"\n",capture_output=True,text=True,encoding="utf-8",timeout=390)
        self.assertEqual(run.returncode,0,run.stderr)
        rows={x["id"]:x["result"] for x in map(json.loads,run.stdout.splitlines())}
        data=[]
        for i,(name,_) in enumerate(cases,2):
            self.assertFalse(rows[i]["isError"],rows[i])
            result=json.loads(rows[i]["content"][0]["text"])
            data.append({"name":name,"result":result})
        self.assertEqual(data[0]["result"]["result"]["value"],11)
        self.assertEqual(data[1]["result"]["result"]["bytes"],[85,166])
        self.assertEqual(data[2]["result"]["result"]["sum"],267)
        self.assertEqual(data[3]["result"]["result"]["r0"],43)
        out=ROOT/"evidencias/wsl_backend_mcp_20261213.json"
        with out.open("x",encoding="utf-8") as f:json.dump(data,f,indent=2)
if __name__=="__main__":unittest.main()

