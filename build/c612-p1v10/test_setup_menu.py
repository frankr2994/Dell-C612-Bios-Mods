"""Offline checks for the F23f menu research. No access to live variables."""

import csv
import lzma
from pathlib import Path
import runpy
import struct
import unittest
from uuid import UUID

import boot_defaults

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
IMAGE = HERE / "runs/X99UD4P-F23f-FullLab-U2r2.bin"
describe = runpy.run_path(str(ROOT / "probes/Read-Ud4pSetup.py"))["describe_rebar"]


class RebarStatusTest(unittest.TestCase):
    def test_native_and_volatile_status(self):
        self.assertEqual(describe("ReBarState", b"\x0e"), "maximum selector 14")
        self.assertEqual(describe("ReBarState", b"\x0e\x00"), "unrecognized layout")
        # The upper PCI location bytes must stay out of the report.
        packed = struct.pack("<IBBH", 180, 14, 1, 0xABCD)
        self.assertEqual(describe("NvStrapsReBarStatus", packed), "status 180, error 14, site 1")

    def test_nvstraps_counted_records(self):
        header = bytes([0, 1, 0]) + bytes(8)
        config = header + b"\x01" + bytes(10) + b"\x01" + bytes(24) + b"\x01" + bytes(7)
        self.assertEqual(describe("NvStrapsReBar", config),
                         "PCI selector 0, global mode 1, GPU selectors 1 (v0.4 layout)")
        for bad in (config[:-1], config + b"\x00", header + b"\x09" + bytes(92),
                    header + b"\x00\x09" + bytes(217), header + b"\x00\x00\x0b" + bytes(77)):
            self.assertEqual(describe("NvStrapsReBar", bad), "unrecognized layout")


def module_pe(image, offset, guid):
    """Unpack the pinned U2r2 DEPEX + GUID-defined LZMA + PE32 layout."""
    boot_defaults.require_bytes(image, offset, UUID(guid).bytes_le, "module GUID")
    start = offset + 24
    size = int.from_bytes(image[start:start + 3], "little")
    start += (size + 3) & ~3
    size = int.from_bytes(image[start:start + 3], "little")
    boot_defaults.require_bytes(image, start + 4, boot_defaults.LZMA_GUID.bytes_le, "LZMA GUID")
    raw = lzma.decompress(image[start + 24:start + size], format=lzma.FORMAT_ALONE, memlimit=32 << 20)
    boot_defaults.require_bytes(raw, 3, b"\x10MZ", "PE32 section")
    return raw[4:int.from_bytes(raw[:3], "little")]


def question_map(pe, package):
    """Inspect the static OneOf and Numeric questions in the selected package."""
    pos = package + 4
    end = package + int.from_bytes(pe[package:package + 3], "little")
    form = None
    current = None
    rows = {}
    while pos < end:
        op, flags = pe[pos:pos + 2]
        length = flags & 0x7F
        if length < 2 or pos + length > end:
            raise ValueError(f"Bad IFR opcode at {pos:#x}")
        if op == 1:
            form = int.from_bytes(pe[pos + 2:pos + 4], "little")
        if op in (5, 7):
            qid, store, offset = struct.unpack_from("<HHH", pe, pos + 6)
            width = 1 << (pe[pos + 13] & 3)
            current = (form, qid)
            rows[current] = [pos, store, offset, width, None]
        elif current and op == 9 and pe[pos + 4] & 0x10:
            rows[current][-1] = int.from_bytes(pe[pos + 6:pos + 6 + width], "little")
        elif current and op == 0x5B and pe[pos + 2:pos + 4] == b"\0\0":
            rows[current][-1] = int.from_bytes(pe[pos + 5:pos + 5 + width], "little")
        elif op == 0x29:
            current = None
        pos += length
    return rows


class MenuMapTest(unittest.TestCase):
    @unittest.skipUnless(IMAGE.is_file(), "Local U2r2 image required for the binary cross-check")
    def test_manifest_against_both_form_packages(self):
        image = IMAGE.read_bytes()
        boot_defaults.check_image(image)
        setup, intel = boot_defaults.read_defaults(image)
        modules = {
            "Setup": (0x820538, "899407D7-99FE-43D8-9A21-79EC328CAC21", 0x146F4, "Setup", setup),
            "Platform": (0x86D178, "ABBCE13D-E25A-4D9F-A1F9-2F7710786892", 0x16834, "IntelSetup", intel),
        }
        with (ROOT / "docs/f23f/setup-map.csv").open(encoding="utf-8", newline="") as stream:
            rows = list(csv.DictReader(stream))
        self.assertEqual(len(rows), 78)
        self.assertEqual(len({(r["Module"], r["Question"]) for r in rows}), len(rows))
        self.assertEqual({r["Module"] for r in rows}, set(modules))
        for name, (start, guid, package, variable, data) in modules.items():
            records = question_map(module_pe(image, start, guid), package)
            for row in rows:
                if row["Module"] != name:
                    continue
                with self.subTest(module=name, question=row["Question"]):
                    key = int(row["Form"], 0), int(row["Question"], 0)
                    pos, store, offset, width, default = records[key]
                    self.assertEqual((pos, store, variable, offset, width),
                                     (int(row["PE_offset"], 0), 1, row["Variable"],
                                      int(row["Offset"], 0), int(row["Bytes"])))
                    value = int.from_bytes(data[offset:offset + width], "little")
                    self.assertEqual(value, int(row["U2r2_StdDefaults"], 0))
                    expected = row["IFR_standard"]
                    self.assertEqual(default, None if expected == "unresolved" else int(expected, 0))


if __name__ == "__main__":
    unittest.main()
