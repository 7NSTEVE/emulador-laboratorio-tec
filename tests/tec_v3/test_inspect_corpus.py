from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import inspect_corpus as app


class InspectCorpusTest(unittest.TestCase):
    def test_selection_is_stable(self):
        with tempfile.TemporaryDirectory() as base:
            with patch.object(app, "load_domain", side_effect=lambda d, *_: {"name": d}):
                got = app.inspect(Path(base), ["documents", "inventory", "inventory"])
        self.assertEqual(list(got["domains"]), ["inventory", "documents"])

    def test_input_never_written(self):
        with tempfile.TemporaryDirectory() as base:
            root = Path(base)
            target = root / "report.json"
            with patch.object(app, "inspect") as entry:
                with self.assertRaises(SystemExit):
                    with patch("sys.argv", ["inspect_corpus", base, "--output", str(target)]):
                        app.main()
                entry.assert_not_called()
            self.assertFalse(target.exists())
