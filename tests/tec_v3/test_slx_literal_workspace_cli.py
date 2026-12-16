
"""Synthetic archives exercise the real --slx entry without any MATLAB execution."""
from pathlib import Path
import json
import os
import subprocess
import tempfile
import unittest
import xml.sax.saxutils
import zipfile

ROOT = Path(__file__).resolve().parents[2]
CLI = Path(os.environ.get("TEC_LAB_CLI", ROOT / "build" / ("lab_cli.exe" if os.name == "nt" else "lab_cli")))

SYSTEM = """<System>
<Block BlockType="Constant" Name="v" SID="1"><P Name="Value">A</P></Block>
<Block BlockType="Scope" Name="Scope" SID="2"/>
<Line><P Name="Src">1#out:1</P><P Name="Dst">2#in:1</P></Line>
</System>"""


@unittest.skipUnless(CLI.is_file(),"lab_cli not built")
class SlxEmbeddedWorkspace(unittest.TestCase):
    def invoke(self, code, source="MATLAB Code", duplicate=False):
        with tempfile.TemporaryDirectory() as t:
            slx=Path(t)/"model.slx"
            workspace=("<ModelWorkspace><P Name='WSDataSource'>" + source +
                       "</P><P Name='WSMATLABCode'>" + xml.sax.saxutils.escape(code) +
                       "</P></ModelWorkspace>")
            with zipfile.ZipFile(slx,"w") as z:
                z.writestr("simulink/blockdiagram.xml",
                           "<ModelInformation><Model>"+workspace*(2 if duplicate else 1)+"</Model></ModelInformation>")
                z.writestr("simulink/systems/system_root.xml",SYSTEM)
                z.writestr("simulink/configSet0.xml","<ConfigSet><P Name='StopTime'>0.05</P></ConfigSet>")
            before=slx.read_bytes()
            r=subprocess.run([str(CLI), "--slx", str(slx)],capture_output=True,
                             encoding="utf-8", timeout=20)
            self.assertEqual(before,slx.read_bytes())
            return json.loads(r.stdout)

    def test_numeric_literals_only(self):
        d=self.invoke("A = [3 5];\nunused = 7;")
        self.assertEqual(d["workspaceSource"],"embedded_model_workspace_literals")
        self.assertEqual(d["status"],"simulated")
        self.assertTrue(all(x==3 for x in d["primarySignal"]))
        self.assertTrue(all(x==5 for x in d["signals"]["Scope[1]"]))

    def test_nonliteral_after_literal_does_not_partially_apply(self):
        for text in ("A = 7;\nB = sin(0);", "A = 7; B = 8;", "A=7;\nA=8;", "A=[1;;2];", "A=[1,,2];"):
            with self.subTest(text=text):
                d=self.invoke(text)
                self.assertEqual(d["workspaceSource"],"unsupported_embedded_workspace")
                self.assertEqual(d["status"],"missing_workspace_variables")
                self.assertEqual(d["missingVariables"],["A"])
                self.assertNotIn("primarySignal",d)

    def test_path_and_duplicate_model_workspaces_never_bind(self):
        for kwargs in ({"source":"MAT-File"}, {"source":"MATLAB File"}, {"duplicate":True}):
            with self.subTest(kwargs=kwargs):
                self.assertEqual(self.invoke("A=5;", **kwargs)["status"],"missing_workspace_variables")


if __name__=="__main__":
    unittest.main()

