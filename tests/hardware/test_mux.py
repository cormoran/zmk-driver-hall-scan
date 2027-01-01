"""Exercise the shared address bus and ADC ordering without Zephyr hardware."""

import subprocess
import tempfile
import unittest
from pathlib import Path


class MultiplexerTest(unittest.TestCase):
    def test_frame(self):
        with tempfile.TemporaryDirectory() as build:
            exe = Path(build) / "mux"
            subprocess.run(
                [
                    "cc",
                    "-std=c11",
                    "-Wall",
                    "-Werror",
                    Path(__file__).with_name("mux_model.c"),
                    "-o",
                    exe,
                ],
                check=True,
            )
            subprocess.run([exe], check=True)


if __name__ == "__main__":
    unittest.main()
