"""Compare the portable encoder against print-to-file results from the Windows U8 driver."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
WIDTH, HEIGHT = 1616, 2328
STRIDE = WIDTH // 8
PIXELS = [(0, 0), (1, 0), (4, 0), (15, 1), (1615, 0), (1607, 3),
          (0, 2327), (1615, 2327), (1613, 2327), (1594, 2324),
          (113, 397), (122, 398), (131, 399), (140, 400),
          (149, 401), (158, 402), (167, 403), (176, 404)]
GOLDEN = {
    "A": "febdd96a6495dc11156735f63d4ea22dea2382b8abcccecd8bcd42a45037ec7f",
    "B": "ce0ac92e79cea54b2339b765125917ba43f817df2e212445a9ed52ee71e1bb5b",
    "bits": "5d7b7997379c20a4479404d2c8d4d0221d8652b40adc927305f395d468fbe28c",
}


def fixture(name):
    rows = bytearray(STRIDE * HEIGHT)
    if name == "bits":
        pixels = PIXELS
    else:
        rectangles = [(200, 240, 160, 8), (208 if name == "B" else 200, 288, 16, 16),
                      (248, 288, 16, 16)]
        pixels = ((x, y) for left, top, width, height in rectangles
                  for y in range(top, top + height) for x in range(left, left + width))
    for x, y in pixels:
        rows[y * STRIDE + x // 8] |= 0x80 >> (x % 8)
    return b"P4\n# U8 portrait\n1616 2328\n" + rows


class U8Encoder(unittest.TestCase):
    def test_driver_bytes_and_incomplete_page(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)
            encoder = path / ("u8encoder.exe" if os.name == "nt" else "u8encoder")
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            str(ROOT / "tools/u8_encode_a4.cpp"), "-o", str(encoder)], check=True)
            page = path / "input.pbm"
            for name, digest in GOLDEN.items():
                with self.subTest(name=name):
                    page.write_bytes(fixture(name))
                    output = path / (name + ".prn")
                    subprocess.run([encoder, page, output], check=True)
                    result = output.read_bytes()
                    self.assertEqual(len(result), 470291)
                    self.assertEqual(hashlib.sha256(result).hexdigest(), digest)
            page.write_bytes(fixture("A")[:-1])
            output = path / "short.prn"
            self.assertNotEqual(subprocess.run([encoder, page, output], capture_output=True).returncode, 0)
            self.assertFalse(output.exists())


if __name__ == "__main__":
    unittest.main()
