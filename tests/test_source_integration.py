from pathlib import Path
import json
import sys
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
from audit_source_integration import audit


class IntegrationTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name).resolve()
        self.build = self.root/"build"
        self.put("src/engine.cpp", '#include "engine.h"\n')
        self.put("src/engine.h","// declared\n")
        self.put("docs/Cierre-de-integracion.md","")
        self.put("CMakeLists.txt","")
        self.put("tests/test_engine.py","import runner\n")
        self.put("tools/runner.py","import adapter\n")
        self.put("tools/adapter.py","a=1\n")
        self.compile_files("src/engine.cpp")
        self.ctest = [{"name":"engine","command":["python",str(self.root/"tests/test_engine.py")]}]

    def put(self, name, contents):
        p = self.root/name
        p.parent.mkdir(parents=True,exist_ok=True)
        p.write_text(contents,encoding="utf-8")

    def compile_files(self,*names):
        self.put("build/compile_commands.json",json.dumps([
            {"file": str(self.root/name),"directory":str(self.build),
             "command":"c++ -o CMakeFiles/labengine.dir/a.obj"}
            for name in names]))

    def review(self,*,qt=False):
        return audit(self.root,self.build,self.ctest,qt=qt)

    def test_connected_graph(self):
        self.assertEqual(self.review(),[])

    def test_fails_cpp_without_target_and_header_without_include(self):
        self.put("src/lost.cpp","void lost(){}")
        self.put("src/orphan.h","// standalone")
        e = self.review()
        self.assertTrue(any("src/lost.cpp" in x for x in e))
        self.assertTrue(any("src/orphan.h" in x for x in e))

    def test_python_cycle_has_no_root_and_unregistered_test_is_flagged(self):
        self.put("tools/lost_one.py","import lost_two\n")
        self.put("tools/lost_two.py","import lost_one\n")
        self.put("tests/test_lost.py","import lost_one\n")
        self.put("docs/audit.md","Found an orphan: tools/lost_one.py.")
        e = self.review()
        for n in ("lost_one.py","lost_two.py","test_lost.py"):
            self.assertTrue(any(n in x for x in e),e)

    def test_explicit_manual_entry_and_ctest_discovery(self):
        self.put("tools/manual_runner.py","")
        self.put("docs/Cierre-de-integracion.md","| `tools/manual_runner.py` | Demonstration. |\n")
        self.put("tests/tec_v3/test_on_disk.py","import adapter\n")
        self.ctest.append({"name":"suite","command":["python","-m","unittest","discover","-s",
                                                 str(self.root/"tests/tec_v3")]})
        self.assertEqual(self.review(),[])

    def test_qml_resource_has_to_be_consumed(self):
        self.put("src/main.cpp",'auto a = "qrc:/qml/Main.qml";')
        self.compile_files("src/engine.cpp","src/main.cpp")
        self.put("src/qml/Main.qml","Item { Child {} }")
        self.put("src/qml/Child.qml","Item {}")
        self.put("src/qml/PackedButUnused.qml","Item {}")
        self.put("src/qml/Unlisted.qml","Item {}")
        self.put("src/resources.qrc", "<RCC><qresource><file>qml/Main.qml</file>"
                 "<file>qml/Child.qml</file><file>qml/PackedButUnused.qml</file></qresource></RCC>")
        e = self.review(qt=True)
        self.assertEqual(len(e),2)
        self.assertTrue(any("PackedButUnused.qml" in x for x in e))
        self.assertTrue(any("Unlisted.qml" in x for x in e))

    def test_loose_sources_in_parallel_folder_are_rejected(self):
        self.put("otro_trabajo/src/code.cpp","void lost(){}")
        self.put("script_suelto.py","")
        self.put("_backups_codex/archived/old.cpp","void old(){}")
        e = self.review()
        self.assertEqual(len(e),2)
        self.assertTrue(any("otro_trabajo/src/code.cpp" in x for x in e))
        self.assertTrue(any("script_suelto.py" in x for x in e))

    def test_empty_or_wrong_build_fails_closed(self):
        self.compile_files("src/other.cpp")
        with self.assertRaises(ValueError):
            self.review()


if __name__ == "__main__":
    unittest.main()

