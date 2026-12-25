"""Read Windows firmware inventory for clock comparisons. No AMI driver or writes."""
import ctypes as ct
import datetime
from pathlib import Path
import struct


def read_table():
    api = ct.WinDLL("kernel32", use_last_error=True).GetSystemFirmwareTable
    api.argtypes = (ct.c_uint32, ct.c_uint32, ct.c_void_p, ct.c_uint32)
    api.restype = ct.c_uint32
    provider = int.from_bytes(b"RSMB", "big")
    size = api(provider, 0, None, 0)
    if not size:
        raise ct.WinError(ct.get_last_error())
    buf = ct.create_string_buffer(size)
    if api(provider, 0, buf, size) != size:
        raise RuntimeError("Firmware table read incomplete")
    return buf.raw


def records(table):
    pos = 0
    while pos + 4 <= len(table):
        kind, length = table[pos:pos + 2]
        if length < 4 or pos + length > len(table):
            raise ValueError("Invalid SMBIOS record length")
        end = table.index(b"\0\0", pos + length)
        strings = table[pos + length:end].split(b"\0")
        yield kind, table[pos:pos + length], strings
        pos = end + 2
        if kind == 127:
            return
    raise ValueError("Missing SMBIOS end marker")


def report(raw):
    _, major, minor, _, length = struct.unpack_from("<4BI", raw)
    if length != len(raw) - 8:
        raise ValueError("SMBIOS size mismatch")
    yield "SMBIOS CLOCK INVENTORY  |  " + datetime.datetime.now().astimezone().isoformat(timespec="seconds")
    yield f"Windows GetSystemFirmwareTable / RSMB {major}.{minor} / {length} bytes"
    yield "Boot inventory only. No live clock, MSR or PCI register measurements."
    yield ""
    for count, (kind, row, strings) in enumerate(records(raw[8:]), 1):
        def label(offset):
            index = row[offset]
            if not 1 <= index <= len(strings):
                return "unknown"
            return ascii(strings[index - 1].decode("ascii", "replace").strip())[1:-1]

        if kind == 0 and len(row) >= 9:
            yield f"BIOS       {label(4)} / {label(5)} / {label(8)}"
        elif kind == 2 and len(row) >= 7:
            yield f"Board      {label(4)} / {label(5)} / revision {label(6)}"
        elif kind == 4 and len(row) >= 24 and "intel" in label(7).lower():
            yield f"Processor  {label(16)}"
            yield f"CPUID      0x{struct.unpack_from('<I', row, 8)[0]:08X}"
            external, maximum, boot = struct.unpack_from("<HHH", row, 18)
            yield f"Type 4    External clock {external} MHz / Boot speed {boot} MHz"
            yield f"          Socket Max Speed {maximum} MHz (system field, not a CPU limit)"
            if len(row) >= 40:
                yield f"          Cores {row[35]} / Enabled {row[36]} / Threads {row[37]}"
                yield f"          Processor characteristics 0x{int.from_bytes(row[38:40], 'little'):04X}"
        elif kind == 4:
            yield "Type 4    Skipped short or non-Intel processor record"
        elif kind in (11, 12):
            status = "Default string" if strings == [b"Default string"] else "contents withheld"
            yield f"Type {kind}    {len(strings)} string(s) / {status}"
        elif kind >= 128:
            tag = "unidentified"
            if kind == 130 and row[4:8] == b"$AMT":
                tag = "$AMT"
            if kind == 131 and row[56:60] == b"vPro":
                # MeshAgent modules/smbios.js uses payload offset 24 plus the 4-byte header.
                minor, major, build, patch = struct.unpack_from("<4H", row, 28)
                tag = f"vPro / ME version {major}.{minor}.{patch}.{build}"
            yield f"Type {kind}   {len(row)} formatted bytes / signature {tag}"
    yield f"End marker reached / {count} records including end marker"


if __name__ == "__main__":
    output = "\n".join(report(read_table())) + "\n"
    root = Path(__file__).resolve().parent.parent
    for number in range(10000):
        filename = root / f"SMBIOS-{number:03d}.TXT"
        try:
            with filename.open("x", encoding="utf-8") as stream:
                stream.write(output)
        except FileExistsError:
            continue
        print(output, "Saved", filename)
        break
    else:
        raise FileExistsError("No unused SMBIOS log number")
