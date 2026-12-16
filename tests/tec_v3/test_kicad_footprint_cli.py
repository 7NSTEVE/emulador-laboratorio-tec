"""CLI → KiCad: instance geometry only, not a thermal or assembly qualification."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest
from xml.etree import ElementTree

from kicad_check import KICAD, ROOT


CLI = ROOT / "build" / ("lab_cli.exe" if os.name == "nt" else "lab_cli")
KICAD_CLI = next((p for p in (KICAD, Path("D:/DevTools/KiCad/10.0/bin/kicad-cli.exe"))
                  if p.is_file()), shutil.which("kicad-cli"))
RESISTOR = "Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P7.62mm_Horizontal"
POLARIZED = "Capacitor_THT:CP_Radial_D10.0mm_P5.00mm"
DIODE_DO41 = "Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal"
LED_5MM = "LED_THT:LED_D5.0mm"


def sexpr(path, root="kicad_sch"):
    """Read S-expressions from local test schematics and the two installed KiCad modules."""
    stack = [[]]
    for token in re.findall(r'"(?:[^"\\]|\\.)*"|[()]|[^\s()"]+', path.read_text(encoding="utf-8")):
        if token == "(":
            stack.append([])
        elif token == ")":
            group = stack.pop()
            stack[-1].append(group)
        else:
            stack[-1].append(json.loads(token) if token.startswith('"') else token)
    if len(stack) != 1 or len(stack[0]) != 1 or stack[0][0][0] != root:
        raise ValueError(f"invalid {root} root")
    return stack[0][0]


def children(tree, name):
    return [entry for entry in tree[1:] if isinstance(entry, list) and entry[0] == name]


@unittest.skipUnless(CLI.is_file(), "build lab_cli before running export tests")
class FootprintCLI(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(dir=CLI.parent)
        self.addCleanup(folder.cleanup)
        self.work = Path(folder.name)

    def invoke(self, preset, *args, expected=0):
        proc = subprocess.run([CLI, "--preset", str(preset), *args], cwd=self.work,
                              capture_output=True, timeout=25)
        self.assertEqual(proc.returncode, expected, (proc.stdout, proc.stderr))
        if expected:
            self.assertTrue(proc.stderr, "a rejected assignment needs a diagnostic")
        return proc

    def export(self, preset, stem, *bindings):
        dest = self.work / (stem + ".kicad_sch")
        opts = [arg for binding in bindings for arg in ("--kicad-footprint", binding)]
        result = self.invoke(preset, "--kicad-out", dest.name, *opts)
        summary = json.loads(result.stdout)
        self.assertIs(summary["ok"], True)
        self.assertEqual(summary["format"], "kicad_sch")
        self.assertEqual(summary["explicitFootprints"], len(bindings))
        self.assertTrue(dest.is_file())
        return dest

    def footprints(self, tree):
        result = {}
        # Only root-level symbol instances count, not nested library definitions.
        for symbol in children(tree, "symbol"):
            props = children(symbol, "property")
            ref, = [p[2] for p in props if p[1] == "Reference"]
            if ref.startswith("#"):
                continue
            fp, = [p[2] for p in props if p[1] == "Footprint"]
            self.assertNotIn(ref, result)
            result[ref] = fp
        return result

    def test_exact_bench_id_and_instance_only(self):
        plain = sexpr(self.export(10, "RC default"))
        assigned = sexpr(self.export(10, "RC assigned", "Rm=" + RESISTOR))
        # Rm is renamed Rm1 by the schematic exporter, never by the CLI lookup.
        self.assertEqual(self.footprints(plain), {"Rm1": "", "C1": "", "VG1": ""})
        self.assertEqual(self.footprints(assigned), {"Rm1": RESISTOR, "C1": "", "VG1": ""})
        self.assertTrue(children(plain, "lib_symbols"))
        self.assertEqual(children(plain, "lib_symbols"), children(assigned, "lib_symbols"))

    def test_repeatable_distinct_assignments_and_no_implicit_defaults(self):
        two = sexpr(self.export(8, "LED", "CP1=" + POLARIZED, "R1=" + RESISTOR))
        self.assertEqual(self.footprints(two), {"CP1": POLARIZED, "R1": RESISTOR, "V1": "", "LED1": ""})
        divider = sexpr(self.export(0, "divider", "R2=" + RESISTOR))
        self.assertEqual(self.footprints(divider), {"R1": "", "R2": RESISTOR, "V1": ""})

    def test_invalid_batch_never_writes_a_partial_file(self):
        good = "Rm=" + RESISTOR
        for preset, assignments in (
            (10, ("Rm1=" + RESISTOR,)), (10, ("rm=" + RESISTOR,)), (10, ("missing=" + RESISTOR,)),
            (10, ("VG1=" + RESISTOR,)), (10, ("W1=" + RESISTOR,)), (10, ("Rm=" + POLARIZED,)),
            (10, (good, "C1=" + POLARIZED)), (3, ("D1=" + RESISTOR,)), (8, ("CP1=" + RESISTOR,)),
            (10, (good, good)), (10, ("Rm=Resistor_THT:Unknown",)), (10, ("Rm",)),
            (10, ("=" + RESISTOR,)), (10, ("Rm=",)), (10, (good + "=extra",)),
        ):
            with self.subTest(preset=preset, assignments=assignments):
                opts = [arg for binding in assignments for arg in ("--kicad-footprint", binding)]
                self.invoke(preset, "--kicad-out", "bad.kicad_sch", *opts, expected=2)
                self.assertEqual(list(self.work.iterdir()), [])

    def test_missing_duplicate_and_wrong_destination(self):
        for args in (("--kicad-footprint", "Rm=" + RESISTOR), ("--kicad-out",),
                     ("--kicad-out", "bad.txt"), ("--kicad-out", "a.kicad_sch", "--kicad-footprint"),
                     ("--kicad-out", "a.kicad_sch", "--kicad-out", "b.kicad_sch")):
            with self.subTest(args=args):
                self.invoke(10, *args, expected=2)
                self.assertEqual(list(self.work.iterdir()), [])

    def test_state_input_uses_original_ids_and_rejects_ambiguity(self):
        source = self.work / "bench.json"
        resistor = {"id": "R97", "kind": "R", "a": "H:4:18", "b": "H:4:26", "nominal": 1000}
        dest = self.work / "from_state.kicad_sch"
        source.write_text(json.dumps({"preset_id": 10, "comps": [resistor]}), encoding="utf-8")
        original = source.read_bytes()
        self.invoke(10, "--state-in", source.name, "--kicad-out", dest.name,
                    "--kicad-footprint", "R97=" + RESISTOR)
        self.assertEqual(self.footprints(sexpr(dest)), {"R97": RESISTOR, "VG1": ""})
        self.assertEqual(source.read_bytes(), original)
        source.write_text(json.dumps({"preset_id": 10, "comps": [resistor, resistor]}), encoding="utf-8")
        duplicate = source.read_bytes()
        self.invoke(10, "--state-in", source.name, "--kicad-out", "ambiguous.kicad_sch",
                    "--kicad-footprint", "R97=" + RESISTOR, expected=2)
        self.assertFalse((self.work / "ambiguous.kicad_sch").exists())
        self.assertEqual(source.read_bytes(), duplicate)

    def test_existing_destination_is_not_replaced(self):
        dest = self.work / "occupied.kicad_sch"
        dest.write_bytes(b"prior content\x00")
        self.invoke(10, "--kicad-out", dest.name, "--kicad-footprint", "Rm=" + RESISTOR, expected=1)
        self.assertEqual(dest.read_bytes(), b"prior content\x00")

    def netlist(self, path):
        target = path.with_suffix(".xml")
        run = subprocess.run([KICAD_CLI, "sch", "export", "netlist", "--format", "kicadxml",
                              "-o", target.name, path.name], cwd=self.work,
                             capture_output=True, timeout=40)
        self.assertEqual(run.returncode, 0, run.stderr)
        tree = ElementTree.parse(target)
        comps = {}
        for component in tree.findall("./components/comp"):
            ref = component.attrib["ref"]
            self.assertNotIn(ref, comps)
            comps[ref] = component.findtext("footprint", "")
        pins, functions = {}, {}
        for net in tree.findall("./nets/net"):
            for terminal in net.findall("node"):
                key = terminal.attrib["ref"] + "." + terminal.attrib["pin"]
                self.assertNotIn(key, pins)
                pins[key] = net.attrib["name"]
                functions[key] = terminal.get("pinfunction")
        return comps, pins, functions

    @unittest.skipUnless(KICAD_CLI, "KiCad CLI required for external netlist comparison")
    def test_kicad_reads_footprint_but_same_six_terminals(self):
        old, before, old_functions = self.netlist(self.export(10, "original"))
        new, after, new_functions = self.netlist(self.export(10, "assigned", "Rm=" + RESISTOR))
        self.assertEqual(old, {"Rm1": "", "C1": "", "VG1": ""})
        self.assertEqual(new, dict(old, Rm1=RESISTOR))
        self.assertEqual(set(before), {ref + "." + pin for ref in old for pin in "12"})
        self.assertEqual(len(set(before.values())), 3)
        for a, b in (("VG1.1", "Rm1.1"), ("Rm1.2", "C1.1"), ("C1.2", "VG1.2")):
            self.assertEqual(before[a], before[b])
        self.assertEqual((after, new_functions), (before, old_functions))

    @unittest.skipUnless(KICAD_CLI, "KiCad CLI required for external netlist comparison")
    def test_kicad_two_footprints_retain_all_eight_terminals_and_polarity(self):
        old, before, old_functions = self.netlist(self.export(8, "bare"))
        new, after, functions = self.netlist(self.export(8, "both", "R1=" + RESISTOR, "CP1=" + POLARIZED, "LED1=" + LED_5MM))
        self.assertEqual(old, {"R1": "", "CP1": "", "V1": "", "LED1": ""})
        self.assertEqual(new, dict(old, R1=RESISTOR, CP1=POLARIZED, LED1=LED_5MM))
        # KiCad 10 Diode_THT / LED_THT authoritative polarity: Pad 1 = Cathode (K), Pad 2 = Anode (A).
        self.assertEqual(before, {
            "V1.1": "/PSU_CH1_POS", "R1.1": "/PSU_CH1_POS", "CP1.1": "/PSU_CH1_POS",
            "R1.2": "/S32L", "LED1.2": "/S32L", "V1.2": "GND", "CP1.2": "GND", "LED1.1": "GND",
        })
        self.assertEqual((after, functions), (before, old_functions))
        self.assertIn(functions["CP1.1"], ("+", "+_1"))
        self.assertIn(functions["CP1.2"], ("-", "-_2"))
        self.assertIn(functions["LED1.1"], ("K", "K_1"))
        self.assertIn(functions["LED1.2"], ("A", "A_2"))

    @unittest.skipUnless(KICAD_CLI, "KiCad installation required")
    def test_installed_through_hole_pad_numbering_and_pitch(self):
        default_path = Path(KICAD_CLI).resolve().parents[1] / "share" / "kicad" / "footprints"
        libraries = Path(os.getenv("KICAD10_FOOTPRINT_DIR", default_path))
        if not libraries.is_dir():
            self.skipTest("KiCad footprint libraries unavailable")
        for name, pitch in ((RESISTOR, 7.62), (POLARIZED, 5.0), (DIODE_DO41, 10.16), (LED_5MM, 2.54)):
            library, footprint = name.split(":")
            mod = libraries / (library + ".pretty") / (footprint + ".kicad_mod")
            pads = children(sexpr(mod, "footprint"), "pad")
            self.assertEqual(sorted(p[1] for p in pads), ["1", "2"])
            positions = {}
            for pad in pads:
                self.assertEqual(pad[2], "thru_hole")
                at, = children(pad, "at")
                positions[pad[1]] = (float(at[1]), float(at[2]))
            self.assertEqual(positions, {"1": (0.0, 0.0), "2": (pitch, 0.0)})


if __name__ == "__main__":
    unittest.main()
