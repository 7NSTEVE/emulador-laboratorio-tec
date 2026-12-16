import tempfile
from pathlib import Path
import unittest
import fritzing_adapter as f

FZP = """<module moduleId="r"><title>Resistor</title><properties><property name="resistance">1k</property></properties>
<views><schematicView><layers image="schematic/r.svg"><layer layerId="schematic"/></layers></schematicView></views>
<connectors><connector id="connector0" name="1" type="male"><views><schematicView><p layer="schematic" svgId="pin0" terminalId="end0"/></schematicView></views></connector>
<connector id="connector1" name="2"><views><schematicView><p svgId="missing"/></schematicView></views></connector></connectors>
<buses><bus id="test"><nodeMember connectorId="connector0"/><nodeMember connectorId="bad"/></bus></buses></module>"""

class FritzingTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        (self.root/"core").mkdir()
        (self.root/"svg"/"core"/"schematic").mkdir(parents=True)
        self.p = self.root/"core"/"r.fzp"
        self.p.write_text(FZP,encoding="utf-8")
        (self.root/"svg"/"core"/"schematic"/"r.svg").write_text(
            '<svg xmlns="http://www.w3.org/2000/svg"><g id="pin0"/><g id="end0"/></svg>',encoding="utf-8")

    def test_connectors_assets_and_buses(self):
        p=f.parse_part(self.p,self.root)
        self.assertEqual(p["module_id"],"r")
        self.assertEqual(len(p["connectors"]),2)
        self.assertTrue(p["connectors"][0]["views"]["schematicView"][0]["svg_id_found"])
        self.assertFalse(p["connectors"][1]["views"]["schematicView"][0]["svg_id_found"])
        self.assertEqual(p["buses"][0]["unresolved_members"],["bad"])
        self.assertFalse(p["simulation_verified"])
        self.assertFalse(p["photorealistic_3d"])

    def test_inventory(self):
        r=f.inventory(self.root,"resistor",1)
        self.assertTrue(r["ok"])
        self.assertEqual(r["matched"],1)
        self.assertEqual(r["counters"]["unresolved_pin_refs"],1)

    def test_reject_traversal_and_entities(self):
        self.p.write_text(FZP.replace("schematic/r.svg","../r.svg"),encoding="utf-8")
        with self.assertRaises(ValueError): f.parse_part(self.p,self.root)
        self.p.write_text('<!DOCTYPE module [<!ENTITY x "a">]><module moduleId="r"/>',encoding="utf-8")
        with self.assertRaises(ValueError): f.parse_part(self.p,self.root)

if __name__=="__main__": unittest.main()

