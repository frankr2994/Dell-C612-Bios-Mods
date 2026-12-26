"""Run after the 32-processor QEMU fixture. No native captures required."""
import contextlib
import io
import unittest
from pathlib import Path

import pcu_gear


class Checks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.log = Path(__file__).parent / "runs/ud4p/pcu/V4P-001.TXT"
        cls.raw = cls.log.read_text(encoding="ascii")

    def test_virtual_results_are_labeled(self):
        with self.assertRaisesRegex(ValueError, "Synthetic"):
            pcu_gear.inspect_log(self.log)
        with contextlib.redirect_stdout(io.StringIO()) as printed:
            pcu_gear.inspect_log(self.log, True)
        self.assertIn("SYNTHETIC", printed.getvalue())
        self.assertEqual(printed.getvalue().count("busy_x1000=31000..31000"), 3)

    def test_invalid_data(self):
        for old, new in (
            ("valid_mask=7FF", "valid_mask=7EF"),
            ("core=0 n=0", "core=1 n=0"),
            ("mp=130000000", "mp=65000000"),
            ("overlap_ticks=178977", "overlap_ticks=178976"),
            ("min_x1000=31000", "min_x1000=32000"),
            ("PCU_WINDOW n=1 valid=1", "PCU_WINDOW n=1 valid=0"),
        ):
            with self.subTest(old=old):
                self.assertIn(old, self.raw)
                with self.assertRaises(ValueError):
                    pcu_gear.loaded(self.raw.replace(old, new, 1).splitlines(), 14)

    def test_energy_wrap(self):
        self.assertAlmostEqual(pcu_gear.power(0xFFFFF000, 0x1000, 357954, 14), 5.0, places=4)


if __name__ == "__main__":
    unittest.main()
