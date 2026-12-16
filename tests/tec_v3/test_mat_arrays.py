"""Own MAT fixtures only. The optional SciPy check is separate."""
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

import mat_arrays as mat


class MatArrayTests(unittest.TestCase):
    def test_column_major_short_and_long_names(self):
        arrays = {"x": [[1, 2, 3], [4, 5, 6]], "signal_long": [[1], [2]], "gain": [[2]]}
        raw = mat.encode(arrays)
        self.assertEqual(raw[124:128], b"\x00\x01IM")
        self.assertEqual(raw[168:176], b"\x01\x00\x01\x00x\x00\x00\x00")
        self.assertEqual(struct.unpack_from("<6d", raw, 184), (1, 4, 2, 5, 3, 6))
        doc = mat.decode(raw)
        self.assertEqual(doc["arrays"], arrays)
        self.assertEqual(doc["origin"]["x"]["shape"], [2, 3])
        self.assertEqual(doc["origin"]["x"]["byte_offset"], 128)
        self.assertNotIn("annotations", doc)
        self.assertEqual(mat.encode(doc["arrays"]), raw)

    def test_explicit_units_and_source_only(self):
        program = "Y=[2 -1;-1 2]\nI=[3;0]\nV=Y\\I"
        raw = mat.export_program(program, {"V": "V", "Y": "mS"})
        doc = mat.decode(raw)
        self.assertEqual(doc["arrays"]["V"], [[2], [1]])
        self.assertEqual(doc["annotations"]["units"], {"V": "V", "Y": "mS"})
        self.assertNotIn("I", doc["annotations"]["units"])
        self.assertEqual(len(doc["annotations"]["program_sha256"]), 64)
        self.assertNotIn("units", mat.decode(mat.export_program(program))["annotations"])

    def test_stale_metadata_detected(self):
        raw = bytearray(mat.encode({"x": [[1, 2]]}, units={"x": "V"}))
        struct.pack_into("<d", raw, 184, 3.0)
        with self.assertRaisesRegex(ValueError, "metadata_values_mismatch"):
            mat.decode(bytes(raw))

    def test_reject_bad_names_shapes_units_and_numbers(self):
        for data in ({}, {"x": []}, {"x": [1, 2]}, {"x": [[1], [2, 3]]},
                     {"1x": [[1]]}, {mat.METADATA: [[1]]}, {"v": [[True]]}, {"v": [[2**54]]},
                     {"v": [[math.nan]]}, {"v": [[1j]]}, {"v": [[1]*(mat.MAX_DIM+1)]}):
            with self.assertRaises(ValueError):
                mat.encode(data)
        for labels in ({"y": "W"}, {"x": ""}, {"x": "bad\n"}, {"x": True}):
            with self.assertRaises(ValueError):
                mat.encode({"x": [[1]]}, units=labels)

    def test_reject_unsupported_header_type_dimension_and_flags(self):
        original = mat.encode({"x": [[1, 2]]})
        for offset, value in ((116, 1), (127, ord("I")), (128, 15), (144, 5), (145, 8),
                              (145, 2), (160, 0), (164, 3), (173, 1), (176, 7)):
            raw = bytearray(original)
            raw[offset] = value
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                mat.decode(bytes(raw))
        for raw in (b"\x89HDF\r\n\x1a\n", b"MATLAB 7.3 MAT-file" + original[19:],
                    original[:128], original + original[128:], original+b"\x00",
                    original[:132]+b"\xff"*4+original[136:],
                    original[:184]+struct.pack("<d", float("inf"))+original[192:]):
            with self.assertRaises(ValueError):
                mat.decode(raw)

    def test_all_truncations_single_matrix(self):
        data = mat.encode({"voltages": [[2.0, 3.0], [4.0, 5.0]]})
        for size in range(len(data)):
            with self.subTest(length=size), self.assertRaises(ValueError):
                mat.decode(data[:size])

    def test_limits(self):
        with self.assertRaisesRegex(ValueError, "file_limit"):
            mat.decode(b"\x00"*(mat.MAX_FILE+1))
        with self.assertRaisesRegex(ValueError, "invalid_array_count"):
            mat.encode({f"x{i}": [[i]] for i in range(mat.MAX_ARRAYS+1)})
        with self.assertRaisesRegex(ValueError, "oversize_dimensions"):
            mat.encode({"x": [[0]*1024]*129})

    def test_cli_no_overwrite_and_no_script_input(self):
        with tempfile.TemporaryDirectory() as root:
            out = Path(root) / "numeric.mat"
            cmd = [sys.executable, "-B", mat.__file__]
            args = ["--statement", "Y=[2 -1;-1 2]", "--statement", "I=[3;0]",
                    "--statement", "V=Y\\I", "--unit", "V", "V", "--output", str(out)]
            result = subprocess.run(cmd+args, capture_output=True, check=True, timeout=10)
            self.assertNotIn("arrays", json.loads(result.stdout))
            initial = out.read_bytes()
            inspection = subprocess.run(cmd+[str(out), "--values"], capture_output=True, check=True, timeout=10)
            self.assertEqual(json.loads(inspection.stdout)["arrays"]["V"], [[2], [1]])
            self.assertNotEqual(subprocess.run(cmd+args, capture_output=True, timeout=10).returncode, 0)
            self.assertEqual(out.read_bytes(), initial)
            with self.assertRaises(ValueError):
                mat.export_program("x=load('work.m')")


if __name__ == "__main__":
    unittest.main()
