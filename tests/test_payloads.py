import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[1] / "tools" / "compare_payloads.py"


class ComparePayloadsTest(unittest.TestCase):
    def test_comparison(self):
        samples = [
            ("10203040", 0, "identiques"),
            ("10:21\n3040", 1, "octet 1"),
            ("102030", 1, "octet 3"),
            ("", 2, "aucun transfert"),
            ("0x12", 2, "invalide"),
            ("1:02", 2, "invalide"),
        ]
        with tempfile.TemporaryDirectory() as temp:
            first, second = [Path(temp) / name for name in ("motif-a.hex", "motif-b.hex")]
            first.write_text("10:20\n30 40\n", encoding="utf-8-sig")
            for content, code, message in samples:
                with self.subTest(content=content):
                    second.write_text(content, encoding="utf-8")
                    result = subprocess.run(
                        [sys.executable, "-X", "utf8", str(SCRIPT), str(first), str(second)],
                        capture_output=True, encoding="utf-8",
                    )
                    self.assertEqual(result.returncode, code)
                    self.assertIn(message, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
