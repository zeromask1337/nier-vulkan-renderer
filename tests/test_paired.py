"""Regression cases for complete-frame selection and release checks."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import paired
import verify_results


class MeasurementWindows(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / "v191Ntest"
        self.root.mkdir()
        (self.root / "gpu.csv").write_text("mono_ns\n4000000\n")
        (self.root / "summary.csv").write_text(
            "i,mode,start,stop,frames,mean_ms,fps,median_ms,p99_ms\n"
            "0,control,1000000,4000000,2,1.0,1000,1.0,1.0\n")
        # A frame starting on the left boundary is excluded. End timestamps
        # are increasing even though a long frame starts before its predecessor.
        self.frames = self.root / "frames.csv"
        self.frames.write_text(
            "frame,mono_ns,dt_ms,result,dispatches\n"
            "0,1000000,1,-1,0\n"
            "1,2000000,1,-1,0\n"
            "2,3000000,1,0,4\n"
            "3,3500000,3,-1,0\n"
            "4,4000000,1,1000001003,4\n"
            "5,5000000,1,-1,0\n")

    def test_exact_boundaries_and_dispatch_rows(self):
        expected = [("control", [1., 1.])]
        self.assertEqual(paired.read(self.root), expected)
        self.assertEqual(verify_results.verify(self.root), expected)
        self.frames.write_text(self.frames.read_text().replace("1000001003,4", "1000001003,5"))
        with self.assertRaisesRegex(ValueError, "dispatch count"):
            verify_results.verify(self.root)

    def test_validate_the_entire_log(self):
        valid = self.frames.read_text()
        for before, after, error in [
            ("5000000,1", "4000000,1", "unordered"),
            ("5000000,1", "5000000,nan", "invalid intervals"),
            ("1000001003,4", "-1,4", "failed presentation"),
            ("3000000,1", "3000000,2", "does not reproduce"),
        ]:
            with self.subTest(error=error):
                self.frames.write_text(valid.replace(before, after))
                with self.assertRaisesRegex(ValueError, error):
                    paired.read(self.root)


if __name__ == "__main__":
    unittest.main()
