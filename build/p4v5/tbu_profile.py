"""Edit an offline T5810ModConfig v0202 payload. No variable services or flash access."""
from argparse import ArgumentParser
from pathlib import Path
from struct import pack_into, unpack_from
from zlib import crc32

# T5810ModConfig.h, pack(1). Header, active profile, three saved profiles, watchdog.
SIZE = 20 + 4*52 + 12
REQUEST = 20 + 24 + 3


def configure(payload, enable):
    if len(payload) != SIZE or unpack_from("<IHH", payload) != (0x30313835, 0x202, SIZE):
        raise ValueError("Expected only the v0202 T5810ModConfig payload")
    data = bytearray(payload)
    pack_into("<I", data, 8, 0)
    if crc32(data) != unpack_from("<I", payload, 8)[0]:
        raise ValueError("Bad config CRC")
    if data[15] > 1:
        raise ValueError("Invalid NVMe setting")
    if enable and (data[-11] or data[-12] >= 2):
        raise ValueError("Safe Mode or pending watchdog recovery")
    data[REQUEST] = int(enable)
    pack_into("<I", data, 8, crc32(data))
    return bytes(data)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("request", choices=["on", "off"])
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    new = configure(args.input.read_bytes(), args.request == "on")
    if args.output.suffix.lower() != ".bin":
        parser.error("Use a new ignored .bin file")
    with args.output.open("xb") as stream:
        stream.write(new)
