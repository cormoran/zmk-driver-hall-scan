"""Compile the frame engine and simulate the four example wiring maps."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
DTS = HERE.parents[1] / "dts" / "hall"


def values(source, name):
    data = re.search(rf"{name} = <([^>]+)>;", source).group(1)
    return [int(v, 0) for v in data.split()]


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
            for name, slots, second, count, offset in [
                ("left-jis", 0x1FFFF, 0x1FFFF, 34, 0),
                ("right-jis", 0xFFFFF, 0xFFFFF, 40, 34),
                ("left-us", 0x2FFFF, 0xFFFF, 33, 0),
                ("right-us", 0x33FFFF, 0x23FFFF, 39, 33),
            ]:
                with self.subTest(name=name):
                    source = (DTS / f"{name}.dtsi").read_text()
                    self.assertEqual(values(source, "slot-mask"), [slots])
                    self.assertEqual(values(source, "second-mask"), [second])
                    self.assertEqual(values(source, "col-offset"), [offset])
                    self.assertEqual(len(values(source, "released")), count)
                    self.assertEqual(len(values(source, "bottom")), count)
                    subprocess.run([exe, hex(slots), hex(second)], check=True)

    def test_transforms(self):
        for layout, left, count in [("jis", 34, 74), ("us", 33, 72)]:
            source = (DTS / f"{layout}.dtsi").read_text()
            self.assertEqual(values(source, "columns"), [count])
            self.assertEqual(values(source, "rows"), [2])
            self.assertEqual(
                re.findall(r"RC\((\d+),(\d+)\)", source),
                [("0", str(col)) for col in range(count)]
                + [("1", str(col)) for col in range(left, count)]
                + [("1", str(col)) for col in range(left)],
            )
            self.assertLessEqual(
                count + count - left, 128, "BLE peripheral position bitmap"
            )


if __name__ == "__main__":
    unittest.main()
