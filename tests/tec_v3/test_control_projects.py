"""TEC v3 static control graph and package roundtrip, no source execution."""
from __future__ import annotations

import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import warnings
import zipfile

from control_projects import (WORKSPACE_SCHEMA, bind_workspace, edit_gain, literal,
                              matlab_source, scan, sha, slx_project)


SYSTEM = "simulink/systems/root.xml"
SOURCE = '<Block BlockType="Gain" SID="1" Name="A"><P Name="Gain">[1 2]</P></Block>'


def links(*entries):
    return "<Relationships>" + "".join(
        f'<Relationship Id="{key}" Type="urn:graph/{kind}" Target="{target}"/>'
        for key, kind, target in entries) + "</Relationships>"


def workspace(data, variables):
    return json.dumps({"schema": WORKSPACE_SCHEMA, "model_sha256": sha(data),
                       "variables": variables}).encode("utf-8")


def embedded(code, source="MATLAB Code"):
    return (f'<ModelWorkspace><P Name="WSDataSource">{source}</P>'
            f'<P Name="WSMATLABCode">{code}</P></ModelWorkspace>')


def fixture(*, subsystem="sub.xml", gain="-K", other=(), extra_blocks="", root_gain="[1 2]",
            workspace_xml=None):
    model = '<Model><System Ref="root"/></Model>'
    if workspace_xml is not None:
        model = f'<ModelInformation><Model>{workspace_xml}<System Ref="root"/></Model></ModelInformation>'
    source = SOURCE.replace("[1 2]", root_gain)
    node = (f'<System>{source}<Block BlockType="SubSystem" SID="2"><System Ref="s"/></Block>'
            '<Block BlockType="Scope" SID="3"/><Line><P Name="Src">1#out:1</P>'
            '<Branch><P Name="Dst">2#in:1</P></Branch><Branch><Branch><P Name="Dst">3#in:2</P>'
            '</Branch></Branch></Line></System>')
    members = [
        ("_rels/.rels", links(("bd", "blockDiagram", "simulink/blockdiagram.xml"),
                              ("c", "configSetInfo", "simulink/config.xml"))),
        ("simulink/blockdiagram.xml", model),
        ("simulink/_rels/blockdiagram.xml.rels", links(("root", "system", "systems/root.xml"))),
        ("simulink/config.xml", '<ConfigSetInfo><ConfigSet Active="true" PartName="/simulink/run.xml"/></ConfigSetInfo>'),
        ("simulink/_rels/config.xml.rels", links(("run", "configSet", "run.xml"))),
        ("simulink/run.xml", '<Config><P Name="StopTime">5</P><P Name="SolverName">ode45</P></Config>'),
        ("metadata/mwcoreProperties.xml", '<Props><matlabRelease>R2024b</matlabRelease></Props>'),
        (SYSTEM, node),
        ("simulink/systems/_rels/root.xml.rels", links(("s", "system", subsystem))),
        ("simulink/systems/sub.xml", f'<System><Block BlockType="Gain" SID="1"><P Name="Gain">{gain}</P></Block>{extra_blocks}</System>'),
        ("opaque.dat", bytes(range(256))),
        *other,
    ]
    buf = io.BytesIO()
    with warnings.catch_warnings(), zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        warnings.simplefilter("ignore", UserWarning)
        for k, v in members:
            z.writestr(k, v)
    return buf.getvalue()


class ControlProjectTests(unittest.TestCase):
    def test_source_not_executed(self):
        result = matlab_source(b"% commented(1)\nA=[1 2;3 4]; % x()\n%{\nB=system('x');\n%}\n"
                               b"y = foo(A');\nmsg='fake(42)';\n")
        self.assertEqual(result["calls_or_indices"], ["foo"])
        self.assertEqual(result["assignments"][0]["shape"], [2, 2])
        self.assertEqual(result["assignments"][0]["literal"], [[1, 2], [3, 4]])
        self.assertEqual(result["assignments"][1]["symbols"], ["A", "foo"])
        self.assertIsNone(result["assignments"][2]["literal"])

    def test_rectangular_finite_literals_only(self):
        self.assertEqual(literal("-[1e-1, .2; 0 -3]"), [[-.1, -.2], [0, 3]])
        for expression in ("A", "sin(0)", "[1;2 3]", "1e360", "[]", "1+1", "[1,,2]", "x;f()"):
            self.assertIsNone(literal(expression))

    def test_subsystem_and_workspace(self):
        data = fixture()
        project = slx_project(data)
        self.assertEqual(project["release"], "R2024b")
        self.assertEqual(project["solver"], {"SolverName": "ode45", "StopTime": "5"})
        self.assertEqual(len(project["systems"]), 2)
        self.assertEqual(project["systems"][0]["edges"], [
            {"src": "1#out:1", "dst": "2#in:1"}, {"src": "1#out:1", "dst": "3#in:2"}])
        self.assertEqual(project["workspace"]["missing"], ["K"])
        self.assertEqual(slx_project(data, {"K": "[1, 2]"})["diagnostics"], [])
        with self.assertRaisesRegex(ValueError, "only_literal"):
            slx_project(data, {"K": "1+1"})

    def test_embedded_literals_are_resolved_not_executed(self):
        code = "A = [-2 1;0 -1];\nB = [0;1];\nC = [10 0];\nx_0 = [0;0];\nK = [211 13];"
        data = fixture(root_gain="A", workspace_xml=embedded(code))
        project = slx_project(data)
        self.assertEqual(project["diagnostics"], [])
        self.assertEqual(project["workspace"], {
            "required": ["A", "K"], "embedded": ["A", "B", "C", "K", "x_0"],
            "resolved_from_embedded": ["A", "K"], "missing": []})
        self.assertEqual(slx_project(data, {"K": "1"})["workspace"]["resolved_from_embedded"], ["A"])
        partial = slx_project(fixture(root_gain="G", workspace_xml=embedded(code)))
        self.assertEqual(partial["workspace"]["missing"], ["G"])
        self.assertEqual(partial["workspace"]["resolved_from_embedded"], ["K"])
        self.assertIn("missing_workspace", partial["diagnostics"])
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / "private.slx").write_bytes(data)
            report = scan(folder)
            self.assertEqual(report["summary"]["embedded_workspace_models"], 1)
            self.assertEqual(report["summary"]["embedded"], 5)
            self.assertEqual(report["summary"]["resolved_from_embedded"], 2)
            self.assertEqual(report["summary"]["missing_workspace_models"], 0)
            self.assertNotIn("211 13", json.dumps(report))

    def test_embedded_must_be_unambiguous_numeric_data(self):
        valid = embedded("K = [1 2];")
        invalid = [embedded("K = [1 2];\n" + line) for line in (
            "V = zeros(3,1);", "disp('not data');", "B = 1 + 2;", "D = [1 2; 3];",
            "K = 42;", "W = 1e999;", "% comment", "X = 1; Y = 2;", "X = K;",
            "E = 3", "A = <code/>1;", "Q = [1,,2];", "A = -[1 3];")]
        invalid += [valid + valid, embedded("K = 2;", "MAT-File"), embedded(""),
                    embedded("K = 2;" + " " * 65536),
                    valid.replace("</ModelWorkspace>", '<P Name="WSMATLABCode">B = 3;</P></ModelWorkspace>')]
        for i, xml in enumerate(invalid):
            with self.subTest(index=i):
                report = slx_project(fixture(workspace_xml=xml))
                self.assertIn("unsupported_embedded_workspace", report["diagnostics"])
                self.assertIn("missing_workspace", report["diagnostics"])
                self.assertEqual(report["workspace"]["missing"], ["K"])
                self.assertEqual(report["workspace"]["embedded"], [])
        # The declaration must be a direct child of the model, not just
        # matching text buried in an annotation or an unrelated subtree.
        fake = fixture(workspace_xml=f"<Note>{valid}</Note>")
        self.assertEqual(slx_project(fake)["workspace"]["missing"], ["K"])

    def test_explicit_materialization_still_requires_every_reference(self):
        data = fixture(root_gain="G", workspace_xml=embedded("K = [1 2];"))
        with self.assertRaisesRegex(ValueError, "missing_workspace_variables"):
            bind_workspace(data, workspace(data, {"G": 3}))
        edited, receipt = bind_workspace(data, workspace(data, {"G": 3, "K": [[4, 5]]}))
        result = slx_project(edited)
        self.assertEqual(receipt["references"], 2)
        self.assertEqual(result["workspace"]["required"], [])
        self.assertEqual(result["workspace"]["embedded"], ["K"])
        self.assertEqual(result["workspace"]["resolved_from_embedded"], [])
        self.assertEqual(result["systems"][1]["blocks"][0]["params"]["Gain"], "[-4 -5]")

    def test_missing_and_cyclic_relationship(self):
        project = slx_project(fixture(subsystem="missing.xml"))
        self.assertIn("missing_relationship", project["diagnostics"])
        self.assertIn("unresolved_subsystem", project["diagnostics"])
        self.assertIn("cyclic_subsystem", slx_project(fixture(subsystem="root.xml"))["diagnostics"])
        with self.assertRaisesRegex(ValueError, "unresolved_structure"):
            edit_gain(fixture(subsystem="../missing.xml"), SYSTEM, "1", "[9 8]")

    def test_gain_roundtrip_preserves_exact_payloads(self):
        data = fixture()
        edited = edit_gain(data, SYSTEM, "1", "[4 5]")
        with zipfile.ZipFile(io.BytesIO(data)) as a, zipfile.ZipFile(io.BytesIO(edited)) as b:
            self.assertEqual(a.namelist(), b.namelist())
            for name in a.namelist():
                orig = a.read(name)
                self.assertEqual(b.read(name), orig.replace(b"[1 2]", b"[4 5]") if name == SYSTEM else orig)
        self.assertEqual(slx_project(edited)["systems"][1]["blocks"][0]["params"]["Gain"], "-K")

    def test_no_wrong_edits(self):
        for value in ("[1; 2]", "nan", "x", "foo()", "[]"):
            with self.assertRaisesRegex(ValueError, "literal_shape_mismatch"):
                edit_gain(fixture(), SYSTEM, "1", value)
        with self.assertRaisesRegex(ValueError, "gain_not_unique"):
            edit_gain(fixture(), SYSTEM, "2", "3")

    def test_unsafe_entries_and_ambiguous_sources(self):
        for name in ("../other.dat", "/abs", "opaque.dat", "OPAQUE.DAT"):
            with self.assertRaises(ValueError):
                slx_project(fixture(other=[(name, "x")]))
        with self.assertRaisesRegex(ValueError, "unsafe_xml"):
            slx_project(fixture(other=[("_rels/bad.xml.rels", "<!DOCTYPE x><Relationships/>")]))

    def test_scan_is_anonymous_deterministic_read_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            a, b = base / "secret.slx", base / "secret.m"
            data = fixture()
            a.write_bytes(data)
            b.write_text("A=[1 2];", encoding="utf-8")
            first = scan(base, verify_gain=True)
            self.assertEqual(first, scan(base, verify_gain=True))
            self.assertEqual(first["summary"]["repacked_models"], 1)
            self.assertEqual(first["summary"]["repacked_members"], 11)
            self.assertEqual(first["summary"]["gain_roundtrips"], 1)
            self.assertEqual(first["summary"]["unmodified_member_checks"], 10)
            self.assertNotIn("secret", json.dumps(first))
            self.assertEqual(a.read_bytes(), data)
            self.assertEqual(len(list(base.iterdir())), 2)

    def test_bind_workspace_signed_gain_and_multiple_systems(self):
        data = fixture(gain="-K", extra_blocks=(
            '<Block BlockType="Integrator" SID="2"><P Name="InitialCondition">x_0</P></Block>'
            '<Block BlockType="Constant" SID="3"><P Name="Value">+scale</P></Block>'),
            root_gain="K")
        values = {"K": [[1.5, -2]], "x_0": [[0], [1]], "scale": 2}
        edited, receipt = bind_workspace(data, workspace(data, values))
        self.assertEqual(receipt["variables"], 3)
        self.assertEqual(receipt["references"], 4)
        self.assertEqual(receipt["systems_updated"], 2)
        self.assertEqual(receipt["other_members_verified"], 9)
        result = slx_project(edited)
        self.assertEqual(result["workspace"]["missing"], [])
        root, sub = result["systems"]
        self.assertEqual(literal(root["blocks"][0]["params"]["Gain"]), [[1.5, -2]])
        self.assertEqual(literal(sub["blocks"][0]["params"]["Gain"]), [[-1.5, 2]])
        self.assertEqual(literal(sub["blocks"][1]["params"]["InitialCondition"]), [[0], [1]])
        self.assertEqual(sub["blocks"][2]["params"]["Value"], "2")
        self.assertIn("missing_workspace", slx_project(data)["diagnostics"])

    def test_bind_workspace_refuses_missing_extra_or_wrong_hash(self):
        data = fixture()
        bad = ((workspace(data, {"X": 2}), "missing_workspace_variables"),
               (workspace(data, {"X": 2, "K": 1}), "unused_workspace_variables"),
               (workspace(b"wrong", {"K": 2}), "workspace_model_hash_mismatch"),
               (workspace(data, {"K": 2}).replace(b'"K": 2', b'"K": 2,"K": 4'), "duplicate_workspace_key"))
        for content, msg in bad:
            with self.subTest(msg=msg), self.assertRaisesRegex(ValueError, msg):
                bind_workspace(data, content)

    def test_workspace_has_no_code_or_nonfinite_or_ambiguous_numbers(self):
        data = fixture()
        for bad in ("system('x')", "[1 2]", False, None, [1, 2], [], [[]], [[1], [1, 2]],
                    [[True]], float("nan"), -float("inf"), 2**53 + 1, {"x": 2}):
            with self.subTest(value=bad), self.assertRaises(ValueError):
                bind_workspace(data, workspace(data, {"K": bad}))
        with self.assertRaisesRegex(ValueError, "unresolved_structure"):
            bind_workspace(fixture(gain="K+1"), workspace(data, {"K": 1}))

    def test_workspace_state_dimensions(self):
        blocks = "".join(f'<Block BlockType="Gain" SID="{sid}"><P Name="Gain">{key}</P></Block>'
                         for sid, key in enumerate("ABC", 2))
        data = fixture(extra_blocks=blocks)
        values = {"A": [[0, 1], [-2, -3]], "B": [[0], [1]], "C": [[1, 0]], "K": [[2, 1]]}
        self.assertEqual(bind_workspace(data, workspace(data, values))[1]["references"], 4)
        for key in ("A", "B", "C", "K"):
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, "state_workspace_shape_mismatch"):
                bind_workspace(data, workspace(data, {**values, key: 0}))

    def test_workspace_cli_writes_only_valid_new_output(self):
        cli = Path(__file__).resolve().parents[2] / "tools" / "tec_v3" / "control_projects.py"
        with tempfile.TemporaryDirectory() as tmp:
            src, cfg, dst = [Path(tmp) / k for k in ("in.slx", "values.json", "out.slx")]
            data = fixture()
            src.write_bytes(data)
            cmd = [sys.executable, "-B", str(cli), str(src), "--workspace", str(cfg), "--output", str(dst)]
            cfg.write_bytes(workspace(data, {"K": "A+1"}))
            self.assertNotEqual(subprocess.run(cmd, capture_output=True, timeout=10).returncode, 0)
            self.assertFalse(dst.exists())
            cfg.write_bytes(workspace(data, {"K": [[1, 2]]}))
            run = subprocess.run(cmd, capture_output=True, check=True, timeout=10)
            self.assertEqual(json.loads(run.stdout)["after"], sha(dst.read_bytes()))
            self.assertEqual(slx_project(dst.read_bytes())["diagnostics"], [])
            self.assertNotEqual(subprocess.run(cmd, capture_output=True, timeout=10).returncode, 0)
            self.assertEqual(src.read_bytes(), data)

    def test_cli_does_not_overwrite(self):
        cli = Path(__file__).resolve().parents[2] / "tools" / "tec_v3" / "control_projects.py"
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "in.slx"
            dst = Path(tmp) / "out.slx"
            data = fixture()
            src.write_bytes(data)
            cmd = [sys.executable, "-B", str(cli), str(src), "--gain", SYSTEM, "1", "[2 4]", "--output", str(dst)]
            subprocess.run(cmd, capture_output=True, check=True, timeout=10)
            self.assertNotEqual(subprocess.run(cmd, capture_output=True, timeout=10).returncode, 0)
            self.assertEqual(src.read_bytes(), data)
            self.assertEqual(slx_project(dst.read_bytes())["systems"][0]["blocks"][0]["params"]["Gain"], "[2 4]")


if __name__ == "__main__":
    unittest.main()
