"""Regression checks on in-memory copies. Run after assemble.py."""
import sys
sys.dont_write_bytecode = True
import tempfile
import unittest
from pathlib import Path
from spec import DELL, BASE, SPLIT, PRIVATE, WORK, REGIONS, private_input, merge, intake
from verify import container, layout, module, header_offsets


class IntegrityTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.stock = private_input()
        cls.raw = PRIVATE.read_bytes()
        _, cls.fv, cls.shift = container(cls.raw, DELL, True)

    def test_protected_spans(self):
        with tempfile.TemporaryDirectory(dir=WORK) as folder:
            for i in (0, 0x11000, 0x15000, 0x800000, 0x840000, 0x950090,
                      DELL+16, self.shift+16, 0xc70000, 0xdae100, 0xde0000, 0xe00000):
                copy = bytearray(self.raw)
                copy[i] ^= 1
                with self.subTest(offset=hex(i)), self.assertRaises(ValueError):
                    layout(self.stock, bytes(copy), Path(folder), "5c")

        for stage, path in REGIONS.items():
            factory = intake(stage)
            region = path.read_bytes()
            owner = bytearray(self.stock)
            owner[SPLIT-1] ^= 1
            owner[0x11001] ^= 1
            merged = merge(bytes(owner), region, stage)
            self.assertEqual(merged[:SPLIT], owner[:SPLIT])
            self.assertEqual(merged[SPLIT:], region[SPLIT-BASE:])
            self.assertEqual(region[:SPLIT-BASE], factory[:SPLIT-BASE])
            for i in (16, 70, SPLIT, len(owner)-1):
                bad = bytearray(owner)
                bad[i] ^= 1
                with self.subTest(stage=stage, owner=i), self.assertRaises(ValueError):
                    merge(bytes(bad), region, stage)
            for i in (0, SPLIT-BASE-1, SPLIT-BASE, len(region)-1):
                bad = bytearray(region)
                bad[i] ^= 1
                with self.subTest(stage=stage, region=i), self.assertRaises(ValueError):
                    merge(self.stock, bytes(bad), stage)
            with self.assertRaises(ValueError):
                merge(self.stock[:-1], region, stage)
            with self.assertRaises(ValueError):
                merge(self.stock, region, "5c" if stage == "5b" else "5b")

    def test_ffs(self):
        for stage, path in REGIONS.items():
            _, fv, _ = container(bytes(BASE)+path.read_bytes(), DELL, True)
            self.check_sections(stage, fv)

    def check_sections(self, stage, fv):
        with tempfile.TemporaryDirectory(dir=WORK) as folder:
            start = 0x2aca68
            for name, offsets in [("T5810ModInitDxe", (0, 16, 28, 68)),
                                  ("T5810Gui", (0, 16, 27, 28))]:
                end = module(fv, start, name, Path(folder), stage)
                length = int.from_bytes(fv[start+20:start+23], "little")
                offsets += (length-2,)
                for offset in offsets:
                    copy = bytearray(fv)
                    copy[start+offset] ^= 1
                    with self.subTest(name=name, offset=offset), self.assertRaises(ValueError):
                        module(bytes(copy), start, name, Path(folder), stage)
                start = end

    def test_header(self):
        self.assertEqual(list(header_offsets(self.fv)), [0])
        self.assertEqual(list(header_offsets(b"\x01"+self.fv[1:])), [])


if __name__ == "__main__":
    unittest.main()
