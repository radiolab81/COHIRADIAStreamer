"""Builds and runs tests/test_dac_offset.cpp (DacFormat.h, offset binary for all DAC widths)."""
import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))


class DacOffsetTest(unittest.TestCase):
    def test_offset_binary_for_all_dac_widths(self):
        compiler = shutil.which("g++") or shutil.which("c++")
        if not compiler:
            self.skipTest("no C++ compiler")
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "test_dac_offset")
            build = subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-O2", "-o", exe,
                                    os.path.join(HERE, "test_dac_offset.cpp")], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.stdout.strip(), "OK", run.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
