import hashlib
from pathlib import Path
import tempfile
import unittest

from ms14_adapter import load_ms14
from tec_v3 import result


class Integration(unittest.TestCase):
    def test_binary_fixture_to_edit_and_reimport(self):
        path = Path(__file__).with_name("fixtures") / "ms14_divider.ms14"
        before_sha = hashlib.sha256(path.read_bytes()).hexdigest()
        src = load_ms14(path)
        self.assertTrue(src["readyForDC"], src["diagnostics"])
        self.assertEqual(before_sha, src["sha256"])
        with tempfile.TemporaryDirectory() as d:
            result_path = Path(d) / "edited.tec.json"
            values = result(src, "R2", 1000, "N102", output=result_path)
            self.assertAlmostEqual(10/3, values["before_V"])
            self.assertAlmostEqual(2.5, values["reimported_V"])
            self.assertEqual("neutral-format-only", values["roundtrip"])
        self.assertEqual(before_sha, hashlib.sha256(path.read_bytes()).hexdigest())


if __name__ == "__main__":
    unittest.main()
