"""Closed real expression grammar: no vendors, external scripts or dynamic code."""
import json
import math
from pathlib import Path
import subprocess
import sys
import unittest

from control_projects import matlab_source
from matlab_numeric import evaluate, parse_expression, parse_program


def numeric(source):
    # Exercise the data representation as well as the front and back ends.
    ast = parse_program(source)
    return evaluate(json.loads(json.dumps(ast, allow_nan=False)))


class NumericTests(unittest.TestCase):
    def test_conductance_example_through_static_projection(self):
        code = r"""% G in mS and I in mA
G = [5 -2 0; -2 7 -1; 0 -1 3];
I = [3; 0; 0];
V = G\I;
r = G*V-I;
p = I.'*V;"""
        scanned = matlab_source(code.encode())
        self.assertTrue(scanned["all_numeric_syntax"])
        program = parse_program(code)
        self.assertEqual([row["ast"] for row in scanned["assignments"]],
                         [row["value"] for row in program["statements"]])
        self.assertEqual(program["statements"][2]["value"]["op"], "solve")
        values = numeric(code)
        for i, expected in enumerate((15/22, 9/44, 3/44)):
            self.assertAlmostEqual(values["V"][i][0], expected)
        self.assertAlmostEqual(values["p"][0][0], 45/22)
        self.assertLess(max(abs(v[0]) for v in values["r"]), 1e-14)

    def test_pivoting_two_rhs_and_transpose(self):
        values = numeric("A=[0 1;2 0]\nB=[6 9;8 10]\nX=A\\B\nY=X'")
        self.assertEqual(values["X"], [[4, 5], [6, 9]])
        self.assertEqual(values["Y"], [[4, 6], [5, 9]])

    def test_vector_range_arithmetic_and_real_transpose(self):
        values = numeric("x=4:-2:0\nv=(x+2).*x/2\nz=2./(1:3)\na=-v.'*v\nb=0:0.1:0.3")
        self.assertEqual(values["x"], [[4, 2, 0]])
        self.assertEqual(values["v"], [[12, 4, 0]])
        self.assertEqual(values["z"], [[2, 1, 2/3]])
        self.assertEqual(values["a"], [[-144, -48, 0], [-48, -16, 0], [0, 0, 0]])
        self.assertEqual(len(values["b"][0]), 4)

    def test_dimension_singularity_and_domain_errors(self):
        for expr in ("[1 2]*[3 4]", "[1 2]+[3;4]", "[1 2]\\[1;2]",
                     "[1 2;2 4]\\[1;2]", "[1 2;3 4]\\1", "1/[1 2]", "1./0", "1e300*1e300",
                     "0:0:1", "2:1", "unknown+1", "1:50000"):
            with self.subTest(expr=expr), self.assertRaises(ValueError):
                numeric("x=" + expr)

    def test_no_partial_program_no_calls_no_indexing(self):
        for code in ("system('ignored')", "x=system('x')", "x=sin(1)", "x=A(2,1)", "x=foo.bar",
                     "x=A{1}", "x=1; y=2", "if x", "x=[1;2 3]", "x=[1 K]", "x=[]",
                     "x=@(y)y", "x=(1+3", "x=...", "%{\nx=1\n%}", "x=1e900", "x='test'"):
            with self.subTest(code=code), self.assertRaises(ValueError):
                parse_program("a=3\n" + code)

    def test_closed_reloaded_nodes(self):
        for bad in ({"op": "system", "args": []}, {"op": "literal", "value": [[math.inf]]},
                    {"op": "literal", "value": [[True]]}, {"op": "variable", "name": "x()"},
                    {"op": "add", "args": []}, {"op": "literal", "value": [[1]], "extra": 1}):
            ast = parse_program("x=1")
            ast["statements"][0]["value"] = bad
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                evaluate(ast)

    def test_shape_limits_before_allocation(self):
        for expr in ("(" * 80 + "x" + ")" * 80, "1+" * 310 + "1", "x" * 9000):
            with self.assertRaises(ValueError):
                parse_expression(expr)
        with self.assertRaises(ValueError):
            numeric("x=1:2000\nz=x'*x")

    def test_static_coverage_not_execution(self):
        info = matlab_source(b"x=1\nf=foo(x)\ny=a+b\nz=A\\x\n")
        self.assertFalse(info["all_numeric_syntax"])
        self.assertEqual([row.get("ast", {}).get("op") for row in info["assignments"]],
                         ["literal", None, "add", "solve"])
        self.assertEqual(info["assignments"][1]["ast_diagnostic"], "calls_or_indexing_not_supported")

    def test_inline_cli(self):
        cli = Path(__file__).resolve().parents[2] / "tools" / "tec_v3" / "matlab_numeric.py"
        run = subprocess.run([sys.executable, "-B", str(cli), "--statement", "x=2:4",
                              "--statement", "v=x*x'"], check=True, capture_output=True, timeout=10)
        self.assertEqual(json.loads(run.stdout)["values"]["v"], [[29]])


if __name__ == "__main__":
    unittest.main()
