"""Offline tests using the locally pinned factory and donor files."""
import unittest

import integrate
from microcode import EXPECTED, FIT, END, START, build, source, verify


class CandidateTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.stock, cls.donor = source()

    def test_single_updates(self):
        for cpu, remaining in [(0x306F2, 4096), (0x406F1, 3072)]:
            image = build(self.stock, self.donor, {cpu})
            self.assertEqual(verify(self.stock, image, {cpu}), remaining)
            for offset in (0, START, START+64, END-1, END, FIT+15, FIT+16, FIT+96, len(image)-1):
                with self.subTest(cpu=cpu, offset=offset), self.assertRaises(ValueError):
                    bad = bytearray(image)
                    bad[offset] ^= 1
                    verify(self.stock, bad, {cpu})

    def test_combined_overflow(self):
        with self.assertRaisesRegex(ValueError, "MPDT"):
            build(self.stock, self.donor, set(EXPECTED))

    def test_refuse_incorrect_inputs(self):
        for stock, donor, selected in [(self.donor, self.stock, {0x306F2}),
                                       (self.stock, self.donor, set()),
                                       (self.stock, self.donor, {0x306F1})]:
            with self.assertRaises(ValueError):
                build(stock, donor, selected)

    def test_gui_region(self):
        stock, payloads = integrate.inputs()
        image = (integrate.HERE / "out/A34-Setup35-StockCPU-WriteLocked-OFFLINE.region").read_bytes()
        audit = integrate.verify.audit_binary
        audit(integrate.BOARD, stock, image, payloads)
        self.assertEqual(image[START:END], stock[START:END])
        self.assertEqual(image[FIT:FIT+416], stock[FIT:FIT+416])
        for offset in [0, START+1, FIT+14, len(image)-64]:
            bad = bytearray(image)
            bad[offset] ^= 1
            with self.assertRaises(ValueError):
                audit(integrate.BOARD, stock, bad, payloads)


if __name__ == "__main__":
    unittest.main()
