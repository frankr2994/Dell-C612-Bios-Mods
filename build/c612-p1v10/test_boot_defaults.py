"""Offline checks with synthetic stores and isolated IFR records. No firmware needed."""

from pathlib import Path
import unittest
from unittest.mock import patch

import boot_defaults as boot


def base_image():
    image = bytearray(0x1000000)
    for start, length, name in (
        (0x200060, "ab1e", b"StdDefaults"),
        (0x200077, "fd04", b"Setup"),
        (0x2006A8, "e317", b"IntelSetup"),
    ):
        header = b"NVAR" + bytes.fromhex(length + " ffffff 83 00") + name + b"\0"
        image[start:start + len(header)] = header
    image[0x200505:0x20050B] = bytes.fromhex("00 01 02 02 01 00")
    image[0x200BF7] = 0xFF
    return image


def setup_pe():
    pe = bytearray(0x1CE00)
    for offset, header, value in (
        (0x1B840, "33093409 de01 0100 7f04", 2),
        (0x1CCFF, "33093409 5402 0100 7f04", 2),
        (0x1B89C, "3a093b09 e001 0100 8104", 1),
        (0x1CD2D, "3a093b09 5502 0100 8104", 1),
    ):
        question = bytes.fromhex("0591 " + header + " 1010000200 5b06000000") + bytes([value])
        question += bytes.fromhex("09073709000000 09073809000001 09073909000002 2902")
        pe[offset:offset + len(question)] = question
    return pe


class BootDefaultsTest(unittest.TestCase):
    def test_stale_external_defaults_rejected_even_when_primary_passes(self):
        image = base_image()
        boot.apply_defaults(image)
        raw = bytearray(4) + image[0x200060:0x201F0B] + bytearray(32)
        with patch.object(boot, "external_record", return_value=raw):
            boot.check_image(image)
            for offset, stale in ((0x4AB, 2), (0xB9B, 0xFF), (0x26, 0xFF)):
                saved = raw[offset]
                raw[offset] = stale
                with self.assertRaisesRegex(ValueError, "External StdDefaults"):
                    boot.check_image(image)
                raw[offset] = saved

    def test_external_record_rejects_bad_header(self):
        with self.assertRaisesRegex(ValueError, "GUID"):
            boot.external_record(base_image())

    def test_local_r2_when_available(self):
        runs = Path(__file__).parent / "runs"
        candidate = runs / "X99UD4P-F23f-FullLab-U2r2.bin"
        if not candidate.is_file():
            self.skipTest("No private U2r2 output in this checkout")
        image = bytearray(candidate.read_bytes())
        boot.check_image(image)
        old = runs / "X99UD4P-F23f-FullLab-U2.bin"
        if old.is_file():
            previous = old.read_bytes()
            with self.assertRaisesRegex(ValueError, "External StdDefaults"):
                boot.check_image(previous)
        image[0x742FF0 + 16] ^= 1
        with self.assertRaisesRegex(ValueError, "FFS header"):
            boot.check_image(image)

    def test_exact_prefix_changes_and_profile(self):
        base = base_image()
        full = base.copy()
        boot.apply_defaults(full)
        expected = base.copy()
        expected[0x200507] = 1
        expected[0x200BF7] = 0
        self.assertTrue(full == expected)
        boot.verify_prefix(base, full)
        full[0x200508] = 1  # changing display priority is outside the profile
        with self.assertRaises(ValueError):
            boot.verify_prefix(base, full)

    def test_unknown_layout_and_wrong_inputs_fail_before_modification(self):
        for pos in (0x20006B, 0x20007B, 0x200082, 0x2006B3, 0x200507, 0x200509, 0x200BF7):
            with self.subTest(pos=hex(pos)):
                image = base_image()
                image[pos] ^= 1
                original = image.copy()
                with self.assertRaises(ValueError):
                    boot.apply_defaults(image)
                self.assertTrue(image == original)
        with self.assertRaises(ValueError):
            boot.read_defaults(b"")

    def test_previous_full_lab_and_independent_regressions(self):
        image = base_image()
        image[0x200BF7] = 0
        setup, intel = boot.read_defaults(image)
        with self.assertRaisesRegex(ValueError, "storage"):
            boot.check_profile(setup, intel)
        setup[0x47F] = 1
        boot.check_profile(setup, intel)
        for data, offset in ((setup, 0x481), (intel, 0x539)):
            data[offset] ^= 1
            with self.assertRaises(ValueError):
                boot.check_profile(setup, intel)
            data[offset] ^= 1
        with self.assertRaises(ValueError):
            boot.check_profile(setup[:-1], intel)
        with self.assertRaises(ValueError):
            boot.check_profile(setup, intel[:-1])

    def test_only_two_standard_storage_default_values_change(self):
        original = setup_pe()
        pe = original.copy()
        boot.apply_storage_ifr(pe)
        self.assertEqual([(pos, x, y) for pos, (x, y) in enumerate(zip(original, pe)) if x != y],
                         [(0x1B856, 2, 1), (0x1CD15, 2, 1)])
        self.assertEqual(len(pe), len(original))
        for pos in (0x1B856, 0x1CD15):
            broken = pe.copy()
            broken[pos] = 2
            with self.assertRaises(ValueError):
                boot.check_setup_ifr(broken, 1)

    def test_wrong_question_store_offset_default_or_option_rejected(self):
        for pos in (0x1B846, 0x1CCFF + 8, 0x1CCFF + 10, 0x1CD15, 0x1B856 + 7, 0x1CD2D + 22):
            pe = setup_pe()
            pe[pos] ^= 1
            original = pe.copy()
            with self.assertRaises(ValueError):
                boot.apply_storage_ifr(pe)
            self.assertTrue(pe == original)

    def test_platform_question_must_default_to_two_links(self):
        pe = bytearray(0x1BC5F) + bytes.fromhex(
            "0591ca04d604190201003905101000ff00"
            "0907db04300000 09075c0a000001 090777030000ff 2902"
        )
        boot.check_platform_ifr(pe)
        pe[0x1BC5F + 21] = 0  # remove both default flags from x4x4
        with self.assertRaises(ValueError):
            boot.check_platform_ifr(pe)


if __name__ == "__main__":
    unittest.main()
