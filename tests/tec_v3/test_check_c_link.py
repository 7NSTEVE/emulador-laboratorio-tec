"""Graph, object and numeric checks for the pinned two-unit project only."""
from fractions import Fraction
import unittest
from unittest import mock

import check_c_link as link


class CLink(unittest.TestCase):
    def test_both_units_include_one_shared_header(self):
        graph = link.fixture_graph()
        self.assertEqual(graph["summary"]["families"], {"c": 1, "cpp": 1, "header": 1})
        self.assertEqual({(e["source"], e["target"]) for e in graph["links"] if "target" in e},
                         {("adc_scale.c", "adc_scale.h"), ("probe.cpp", "adc_scale.h")})

    def test_modified_fixture_stops_before_any_program_launch(self):
        with mock.patch.dict(link.PINS, {"probe.cpp": "0" * 64}), mock.patch.object(link.subprocess, "run") as run:
            with self.assertRaisesRegex(ValueError, "unrecognized fixture"):
                link.check(execute=True)
            run.assert_not_called()

    def test_check_compiler_graph_including_line_continuation(self):
        rule = "adc_scale.c.o: adc_scale.c " + chr(92) + "\n adc_scale.h\n"
        link.check_dependencies(rule, link.FIXTURE, "adc_scale.c", "adc_scale.h")
        with self.assertRaisesRegex(ValueError, "dependency mismatch"):
            link.check_dependencies(rule.replace(".h", ".hpp"), link.FIXTURE, "adc_scale.c", "adc_scale.h")

    def test_symbol_must_have_correct_linkage(self):
        link.check_symbols("000000 T adc_microvolts", "T")
        link.check_symbols("U adc_microvolts", "U")
        for output in ("U adc_microvolts", "000 T _Z14adc_microvolts", "", "T adc_microvolts\nT adc_microvolts"):
            with self.subTest(output=output), self.assertRaisesRegex(ValueError, "symbol"):
                link.check_symbols(output, "T")

    def test_missing_incorrect_or_reordered_rows_fail(self):
        with self.assertRaisesRegex(ValueError, "incomplete"):
            link.verify_values(b"1000000 0 0\n")
        for invalid in (b"1000000 0 1\n", b"1000000 1 244\n", b"2500000 0 0\n"):
            with self.subTest(row=invalid), self.assertRaisesRegex(ValueError, "numeric mismatch"):
                link.verify_values(invalid * 16384)

    @unittest.skipUnless(link.toolchain(), "requires a local GNU C/C++ and binutils toolchain")
    def test_compile_link_and_compare_every_code(self):
        report = link.check(execute=True)
        self.assertTrue(report["executed"])
        self.assertEqual([o["symbolType"] for o in report["objects"]], ["T", "U"])
        self.assertEqual(len({o["format"] for o in report["objects"]}), 1)
        numeric = report["numeric"]
        self.assertEqual(numeric["checkedRows"], 16384)
        self.assertEqual(numeric["code2048Uv"], [500122, 1250305, 1650403, 2500611])
        self.assertLess(Fraction(numeric["maxRoundingErrorUv"]), Fraction(1, 2))


if __name__ == "__main__":
    unittest.main()
