"""Synthetic T5810Probe v4 records. No physical captures or firmware required."""
import unittest
from unittest.mock import patch
from bench import ratios_1650, summarize


def sample():
    intel = bytearray(0x165E)
    intel[0x1271] = intel[0xB1] = 1
    msrs = {
        "08B BIOS_SIGN_ID": 0x4300000000,
        "13A BOOT_GUARD_SACM_INFO": 0,
        "0CE PLATFORM_INFO": 0x30002300,
        "194 FLEX_RATIO": 0xE0000,
        "1A0 MISC_ENABLE": 0x10000,
        "1AD TURBO_RATIO_LIMIT": 0xBBAA242425252626,
        "1AF TURBO_RATIO_LIMIT2": 0,
        "606 RAPL_POWER_UNIT": 3,
        "610 PKG_POWER_LIMIT": 0x8000854000008460,
    }
    rows = ["CPU brand=Intel(R) Xeon(R) CPU E5-1650 v3 @ 3.50GHz"]
    for i in range(12):
        rows.append(f"CPU index={i} bsp={int(i == 0)} package=0 core={i//2} thread={i%2} "
                    f"apic={i:X} flags=2 signature=000306F2 guard=1 tsc=1234")
        rows.extend(f"  MSR {name} valid=1 value={value:016X}" for name, value in msrs.items())
    return "\r\n".join(rows) + "\r\n", intel


class BenchTests(unittest.TestCase):
    def test_saved_power_is_separate_from_preboot_readback(self):
        log, intel = sample()
        intel[0x124C:0x1257] = bytes.fromhex("B9 00 01 38 00 01 01 CD 00 01 00")
        intel[0x1242] = intel[0x14A1] = 1
        intel[0x1249:0x124B] = b"\x00\x08"
        files = {"Setup.bin": bytes(0x3F1), "IntelSetup.bin": intel}
        with patch("bench.verify", return_value=(log, files)):
            result = "\n".join(summarize(None, fixture=True))
        self.assertIn("Saved PL1=185 W override=1 window=56 s | PL2=205 W enabled=1 | power lock=0", result)
        self.assertIn("CB2 0x0800 has unverified Xeon semantics", result)
        self.assertIn("Preboot MSR 610 PL1=140 W enabled=1 | PL2=168 W", result)

    def test_inventory_remains_available_when_ratio_review_fails(self):
        log, intel = sample()
        files = {"Setup.bin": bytes(0x3F1), "IntelSetup.bin": intel}
        with patch("bench.verify", return_value=(log, files)):
            self.assertIn("1AD layout", "\n".join(summarize(None, fixture=True, preview=[39])))
        fault = log.replace("1AD TURBO_RATIO_LIMIT valid=1", "1AD TURBO_RATIO_LIMIT valid=0", 1)
        with patch("bench.verify", return_value=(fault, files)):
            result = "\n".join(summarize(None, fixture=True))
            self.assertIn("Missing guarded MSR 1AD", result)
            self.assertIn("ReBAR preset preview", result)
            with self.assertRaises(ValueError):
                summarize(None, fixture=True, preview=[39])

    def test_decode_and_preserve_unused_bytes(self):
        lines = "\n".join(ratios_1650(*sample(), [41, 40, 40, 40, 40, 40]))
        self.assertIn("38x 38x 37x 37x 36x 36x", lines)
        self.assertIn("PL1=140 W enabled=1 | PL2=168 W enabled=1 | package power lock=1", lines)
        self.assertIn("bbaa242425252626 -> bbaa282828282829", lines)
        self.assertIn("bbaa272727272727", "\n".join(ratios_1650(*sample(), [39])))

    def test_bad_ratio_table(self):
        for bad in ([34], [51], [39, 39], [40, 39, 40, 39, 39, 39]):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                ratios_1650(*sample(), bad)

    def test_identity_or_coverage_error(self):
        log, intel = sample()
        for old, new in [("apic=B ", "apic=0 "), ("core=5 thread=1", "core=4 thread=0"),
                         ("000306F2", "000406F1"), ("guard=1", "guard=0"),
                         ("194 FLEX_RATIO valid=1", "194 FLEX_RATIO valid=0"),
                         ("00000000000E0000", "00000000001E0000"),
                         ("BBAA242425252626", "BBAA242425252627"),
                         ("13A BOOT_GUARD_SACM_INFO valid=1", "13A BOOT_GUARD_SACM_INFO valid=0")]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                ratios_1650(log.replace(old, new, 1), intel, [39])
        self.assertEqual(ratios_1650(log.replace("1650", "1680"), intel), [])
        with self.assertRaises(ValueError):
            ratios_1650(log.replace("1650", "1680"), intel, [39])

    def test_lock_and_policy_conflicts(self):
        log, intel = sample()
        locked = log.replace("00000000000E0000", "00000000001E0000")
        self.assertIn("preview withheld", "\n".join(ratios_1650(locked, intel, [39])))
        for modified in (log + "  PACKAGE_MISMATCH id=0", log.replace("0000004300000000", "0000000000000000")):
            self.assertIn("preview withheld", "\n".join(ratios_1650(modified, intel, [39])))
        for offset in (0x1271, 0xB1, 0x14B3, 0xA1, 0x14D5, 0x155A):
            edited = intel.copy()
            edited[offset] ^= 1
            lines = "\n".join(ratios_1650(log, edited, [39]))
            self.assertIn("preview withheld", lines)
            self.assertNotIn("1AD layout", lines)


if __name__ == "__main__":
    unittest.main()
