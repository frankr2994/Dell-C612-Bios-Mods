"""GA-X99-UD4P F23f dual U.2 boot profile. No runtime firmware writes.

As a command, compare the boot fields in a private capture or an image's
StdDefaults against the working profile. The builder also checks the IFR
in the decompressed Setup and Platform modules after repacking.
"""

import argparse
import lzma
from pathlib import Path
import struct
import sys
from uuid import UUID

SETUP = 0x200088
INTEL_SETUP = 0x2006BE
STORAGE = 0x47F
OTHER_PCI = 0x481
IOU2 = 0x539
UEFI_ONLY = 0x01
LEGACY_ONLY = 0x02
X4X4 = 0x00
AUTO = 0xFF
PRIMARY = 0x200060
DEFAULTS_SIZE = 0x1EAB
EXTERNAL = 0x742FF0
EXTERNAL_END = 0x7433E8
EXTERNAL_GUID = UUID("9221315B-30BB-46B5-813E-1B1BF4712BD3")
LZMA_GUID = UUID("EE4E5898-3914-4259-9D6E-DC7BD79403CF")
# PE file offsets of the two OneOf opcodes for each Setup byte.
STORAGE_QUESTIONS = ((0x1B840, 0x01DE), (0x1CCFF, 0x0254))
OTHER_PCI_QUESTIONS = ((0x1B89C, 0x01E0), (0x1CD2D, 0x0255))

# Platform Q0219, x4x4 selected for standard and manufacturing defaults.
IOU2_QUESTION = 0x1BC5F
IOU2_X4X4_IFR = bytes.fromhex(
    "0591ca04d604190201003905101000ff00"
    "0907db04300000" "09075c0a000001" "090777030000ff" "2902"
)


def require_bytes(data, start, expected, what):
    if data[start:start + len(expected)] != expected:
        raise ValueError(f"Unexpected {what} at {start:#x}")


def read_defaults(image):
    """Check the enclosing NVAR record and its two specific nested stores."""
    if len(image) != 0x1000000:
        raise ValueError("Expected a 16 MiB UD4P F23f image")
    for offset, name, size in ((0x200060, b"StdDefaults", 0x1EAB),
                               (0x200077, b"Setup", 0x04FD),
                               (0x2006A8, b"IntelSetup", 0x17E3)):
        header = b"NVAR" + struct.pack("<H", size) + b"\xff\xff\xff\x83\x00" + name + b"\0"
        require_bytes(image, offset, header, name.decode() + " header")
    return image[SETUP:SETUP + 0x4EC], image[INTEL_SETUP:INTEL_SETUP + 0x17CD]


def check_profile(setup, intel):
    if len(setup) != 0x4EC or len(intel) != 0x17CD:
        raise ValueError("Unexpected Setup or IntelSetup length")
    for label, data, offset, wanted in (
        ("Setup storage", setup, STORAGE, UEFI_ONLY),
        ("Setup other PCI", setup, OTHER_PCI, UEFI_ONLY),
        ("IntelSetup PCIE_3", intel, IOU2, X4X4),
    ):
        if data[offset] != wanted:
            raise ValueError(f"{label} at {offset:#x} is {data[offset]:#04x}, expected {wanted:#04x}")


def apply_defaults(image):
    """Modify only the two audited bytes of the in-memory FullLab image."""
    setup, intel = read_defaults(image)
    if (setup[STORAGE], setup[OTHER_PCI], intel[IOU2]) != (LEGACY_ONLY, UEFI_ONLY, AUTO):
        raise ValueError("Unexpected F23f base storage, other PCI or PCIE_3 default")
    image[SETUP + STORAGE] = UEFI_ONLY
    image[INTEL_SETUP + IOU2] = X4X4


def verify_prefix(base, full):
    """Reject collateral changes anywhere before the DXE volume."""
    check_profile(*read_defaults(full))
    # Use independently audited absolute offsets for this comparison.
    expected = bytearray(base[:0x280000])
    expected[0x200507] = 0x01
    expected[0x200BF7] = 0x00
    if full[:0x280000] != expected:
        raise ValueError("Unexpected change outside the two StdDefaults fields before DXE")


def external_record(image):
    """Decode the second StdDefaults inside the F23f NVRAM external defaults FFS."""
    slot = image[EXTERNAL:EXTERNAL_END]
    require_bytes(slot, 0, EXTERNAL_GUID.bytes_le, "external defaults GUID")
    require_bytes(slot, 17, b"\xaa\x02\0", "FREEFORM header")
    size = int.from_bytes(slot[20:23], "little")
    if ((size + 7) & ~7) != len(slot) or slot[size:] != b"\xff" * (len(slot) - size):
        raise ValueError("External defaults slot boundary changed")
    if slot[23] != 0xF8 or (sum(slot[:17]) + sum(slot[18:23])) & 0xFF:
        raise ValueError("Invalid external defaults FFS header")
    header = (size - 24).to_bytes(3, "little") + b"\x02" + LZMA_GUID.bytes_le + struct.pack("<HH", 24, 1)
    require_bytes(slot, 24, header, "LZMA section")
    require_bytes(slot, 53, struct.pack("<Q", 0x1ECF), "external defaults length")
    decoder = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE, memlimit=32 << 20)
    data = decoder.decompress(slot[48:size], max_length=0x1ED0)
    if len(data) != 0x1ECF or not decoder.eof or decoder.unused_data:
        raise ValueError("Incomplete or oversized external defaults")
    require_bytes(data, 0, bytes.fromhex("cf1e0019"), "raw section")
    return data


def verify_mirror(image):
    data = external_record(image)
    if data[4:4 + DEFAULTS_SIZE] != image[PRIMARY:PRIMARY + DEFAULTS_SIZE]:
        raise ValueError("External StdDefaults differ from the primary record")
    return data


def check_image(image):
    check_profile(*read_defaults(image))
    verify_mirror(image)


def check_setup_ifr(pe, storage_default):
    # Check the full OneOf, its explicit standard UINT8 Default and option list.
    # Both questions share the same VarStore byte. Option encodings differ
    # from Boot Mode Selection, where UEFI Only is 02.
    for questions, prompt, offset, default in (
        (STORAGE_QUESTIONS, 0x0933, STORAGE, storage_default),
        (OTHER_PCI_QUESTIONS, 0x093A, OTHER_PCI, UEFI_ONLY),
    ):
        for position, qid in questions:
            one_of = struct.pack("<BB5H", 0x05, 0x91, prompt, prompt + 1, qid, 1, offset)
            flags_and_default = bytes.fromhex("1010000200 5b06000000") + bytes([default])
            options = bytes.fromhex("09073709000000 09073809000001 09073909000002 2902")
            require_bytes(pe, position, one_of + flags_and_default + options, f"Setup Q{qid:04X}")


def apply_storage_ifr(pe):
    check_setup_ifr(pe, LEGACY_ONLY)
    for position, _ in STORAGE_QUESTIONS:
        pe[position + 0x11 + 5] = UEFI_ONLY  # 17-byte OneOf, then EFI_IFR_DEFAULT.Value
    check_setup_ifr(pe, UEFI_ONLY)


def check_platform_ifr(pe):
    require_bytes(pe, IOU2_QUESTION, IOU2_X4X4_IFR, "Platform Q0219 x4x4 defaults")


def main():
    parser = argparse.ArgumentParser(description="Read the three UD4P boot profile fields only.")
    parser.add_argument("source", type=Path, help="capture directory or F23f SPI image (StdDefaults only)")
    path = parser.parse_args().source
    try:
        if path.is_dir():
            setup = (path / "Setup.bin").read_bytes()
            intel = (path / "IntelSetup.bin").read_bytes()
            check_profile(setup, intel)
        else:
            check_image(path.read_bytes())
    except (OSError, ValueError, lzma.LZMAError) as exc:
        sys.exit(str(exc))
    print("Storage and other PCI = UEFI Only, PCIE_3 = x4x4")


if __name__ == "__main__":
    main()
