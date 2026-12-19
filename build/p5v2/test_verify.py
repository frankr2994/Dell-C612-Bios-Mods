"""Regression checks on in-memory copies. Run after assemble.py."""
import sys
sys.dont_write_bytecode = True
import tempfile
import unittest
from pathlib import Path
from spec import DELL, OUT, WORK, intake
from verify import container, layout, module, header_offsets


class IntegrityTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.stock = intake()
        cls.raw = OUT.read_bytes()
        _, cls.fv, cls.shift = container(cls.raw, DELL, True)

    def test_protected_spans(self):
        with tempfile.TemporaryDirectory(dir=WORK) as folder:
            for i in (0, 0x11000, 0x15000, 0x800000, 0x840000, 0x950090,
                      DELL+16, self.shift+16, 0xc70000, 0xdae100, 0xde0000, 0xe00000):
                copy = bytearray(self.raw)
                copy[i] ^= 1
                with self.subTest(offset=hex(i)), self.assertRaises(ValueError):
                    layout(self.stock, bytes(copy), Path(folder))

    def test_ffs(self):
        with tempfile.TemporaryDirectory(dir=WORK) as folder:
            start = 0x2aca68
            for name, offsets in [("T5810ModInitDxe", (0, 16, 28, 68)),
                                  ("T5810Gui", (0, 16, 27, 28))]:
                end = module(self.fv, start, name, Path(folder))
                length = int.from_bytes(self.fv[start+20:start+23], "little")
                offsets += (length-2,)
                for offset in offsets:
                    copy = bytearray(self.fv)
                    copy[start+offset] ^= 1
                    with self.subTest(name=name, offset=offset), self.assertRaises(ValueError):
                        module(bytes(copy), start, name, Path(folder))
                start = end

    def test_header(self):
        self.assertEqual(list(header_offsets(self.fv)), [0])
        self.assertEqual(list(header_offsets(b"\x01"+self.fv[1:])), [])


if __name__ == "__main__":
    unittest.main()
