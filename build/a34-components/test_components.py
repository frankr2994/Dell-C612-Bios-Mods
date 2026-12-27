"""Offline tests using the locally pinned factory and donor files."""
import unittest
import tempfile
from pathlib import Path

import integrate
from microcode import EXPECTED, FIT, END, START, build, read_entries, source, verify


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

    def test_uefiextract_cpu_regions(self):
        integrate.inputs()
        def diagnostics(output):
            return [line for part in output for line in part.splitlines()
                    if b"| FIT Header |" not in line and b"| Microcode | CpuSignature:" not in line]

        with tempfile.TemporaryDirectory(dir=integrate.HERE) as tmp:
            parse = integrate.verify.parse_a76
            base, rows = parse(self.stock, Path(tmp) / "base")
            for cpu in EXPECTED:
                path = integrate.HERE / f"out/A34-{cpu:05X}-only-OFFLINE.region"
                image = path.read_bytes()
                verify(self.stock, image, {cpu})
                output, actual = parse(image, Path(tmp) / path.stem)
                self.assertEqual(diagnostics(output), diagnostics(base))
                self.assertEqual(len(actual), len(rows))
                # Only aggregate CRCs, early payloads and their trailing pad may differ.
                for old, new in zip(rows, actual):
                    if old == new:
                        continue
                    self.assertEqual(old[:2] + old[5:], new[:2] + new[5:])
                    if old[0] == "Intel microcode" or old[2] == "00977090":
                        continue
                    self.assertIn(old[2], {"00800000", "00950000", "00950078", "00DAE000", "00DAE100"})
                    self.assertEqual(old[2:4], new[2:4])
                parsed = [(int(r[2], 16), int(r[3], 16)) for r in actual if r[0] == "Intel microcode"]
                self.assertEqual(parsed, [(start+0x800000, len(block))
                                          for start, _, _, block in read_entries(image, 5).values()])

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
