"""Simulate sparse and dense chains, including the last shift-register output."""

import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent


class ChainTest(unittest.TestCase):
    def test_frame(self):
        with tempfile.TemporaryDirectory() as build:
            exe = Path(build) / "chain"
            subprocess.run(
                [
                    "cc",
                    "-std=c11",
                    "-Wall",
                    "-Werror",
                    HERE / "chain_model.c",
                    "-o",
                    exe,
                ],
                check=True,
            )
            for slots, second in [
                (1, 0),
                (0x800000, 0x800000),
                (0x85, 0x04),
                (0xAAAAAA, 0x222222),
                (0xFFFFFF, 0xFFFF),  # Forty sensors across all 24 outputs.
            ]:
                with self.subTest(slots=slots, second=second):
                    subprocess.run([exe, hex(slots), hex(second)], check=True)


if __name__ == "__main__":
    unittest.main()
