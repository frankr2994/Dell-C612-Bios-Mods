"""Independent A34 verifier. No GenFfs, assembly imports or work-file FFS inputs."""
import argparse
import lzma
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
from uuid import UUID
from zlib import crc32

sys.dont_write_bytecode = True
from spec import (HERE, WORK, OUT, EXTRACT, LEGACY, DRIVER, GUI, GUID, DEPEX,
                  PE, HASH, DELL, MAIN, END, FREE, intake, require, digest)

# Reproducibility pin for the approved input set and local BaseTools version.
EXPECTED = "a05ef5e109fb822dedbb1467240e689f05f67c9fd1a5184211a6e1b3031d0bea"
LEAVES = "f758396a8c799c789df5783baad6c2d03513c751b117bd5efbe971c52ad01cee"
PHYSICAL = [0x800000, 0x840000, 0x880000, 0x8B0000, 0x8F0000, 0x950000,
            0xDAE000, 0xDBE000, 0xDDF000, 0xE00000]


def size(data, pos):
    return int.from_bytes(data[pos:pos+3], "little")


def ffs(data, start, guid, kind):
    n = size(data, start+20)
    file = data[start:start+n]
    require(24 <= n == len(file) and file[:16] == UUID(guid).bytes_le, guid)
    require(file[17:20] == bytes([0xaa, kind, 0]) and file[23] == 0xf8 and
            (sum(file[:17])+sum(file[18:23])) % 256 == 0, "FFS checksum/state")
    end = (start+n+7) & ~7
    require(data[start+n:end] == b"\xff"*(end-start-n), "FFS alignment")
    return file, end


def container(raw, pos, dell):
    guid = ("D099460A-8CC9-4B05-A5C3-24BCF51BBBCA" if dell else
            "9E21FD93-9C72-4C15-8C4B-E77F1DB2D792")
    file, end = ffs(raw, pos, guid, 11)
    require(size(file, 24) == len(file)-24 and file[27] == 2 and
            file[28:44] == UUID("EE4E5898-3914-4259-9D6E-DC7BD79403CF").bytes_le and
            file[44:53] == bytes.fromhex("18000100 5d00000001"), "Guided LZMA")
    base = 16 if dell else 0x10000
    length = 0x45e000 if dell else 0x996000
    require(int.from_bytes(file[53:61], "little") == base+length, "LZMA length")
    data = lzma.decompress(file[48:], format=lzma.FORMAT_ALONE)
    require(len(data) == base+length and size(data, 0) == base-4 and data[3] == 25
            and size(data, base-4) == length+4 and data[base-1] == 23, "FV section")
    return data[:base], data[base:], end


def module(fv, pos, name, folder):
    file, end = ffs(fv, pos, GUID[name], 7 if name == DRIVER else 9)
    sections = []
    i = 24
    while i < len(file):
        n = size(file, i)
        require(4 <= n <= len(file)-i, "Section length")
        sections.append((file[i+3], file[i+4:i+n]))
        i = (i+n+3) & ~3
    pe = PE[name].read_bytes()
    expected = [(19, DEPEX)] if name == DRIVER else []
    expected += [(16, pe), (21, (name+"\0").encode("utf-16le"))]
    require(sections == expected and digest(sections[-2][1]) == HASH[name], name)
    (folder / (name+".ffs")).write_bytes(file)
    (folder / (name+".efi")).write_bytes(sections[-2][1])
    return end


def layout(stock, image, folder):
    require(len(image) == len(stock) and stock[:DELL] == image[:DELL]
            and stock[END:] == image[END:], "Protected SPI bytes")
    pre, old, orig = container(stock, DELL, True)
    newpre, new, shifted = container(image, DELL, True)
    require(pre == newpre and orig == MAIN and shifted > orig, "Dell envelope")
    a, main, free = container(stock, orig, False)
    b, moved, after = container(image, shifted, False)
    require(a == b and main == moved and free == FREE and after <= END and
            stock[orig:free] == image[shifted:after], "Main DXE identity")
    require(stock[free:END] == b"\xff"*(END-free) and
            image[after:END] == b"\xff"*(END-after), "Parent free space")
    pos = 0x2aca68
    require(old[:pos] == new[:pos] and old[pos:] == b"\xff"*1775000, "Dell stock data")
    for name in (DRIVER, GUI):
        pos = module(new, pos, name, folder)
    require(new[pos:] == old[pos:], "Dell tail")
    return old, new, main, shifted, after, len(new)-pos


def invoke(*args, cwd, status=0):
    p = subprocess.run(args, cwd=cwd, capture_output=True)
    require(p.returncode == status, f"{Path(args[0]).name} exit {p.returncode}")
    return p.stdout, p.stderr


def parse(raw, folder, name):
    path = folder / name
    path.write_bytes(raw)
    ne = invoke(EXTRACT, name, "report", cwd=folder)
    # Invoke the 0.28 parser with an absent GUID. Never rebuild a stock pad.
    legacy = invoke(LEGACY, name, "00000000-0000-0000-0000-000000000000",
                    "10", PE[GUI], "-o", "unused.bin", cwd=folder, status=41)
    require(b"No replacements" in legacy[0] and not (folder/"unused.bin").exists(),
            "Legacy parser no-op")
    rows = []
    for line in (folder/(name+".report.txt")).read_text(encoding="utf8").splitlines()[1:]:
        fields = [s.strip() for s in line.split("|", 5)]
        require(len(fields) == 6, "A76 row")
        rows.append(fields)
    return (ne, legacy), rows


def header_offsets(data):
    # Independent signature census, excluding code literals without valid headers.
    for match in re.finditer(b"_FVH", data):
        i = match.start()-40
        if i < 0 or i+56 > len(data):
            continue
        length = int.from_bytes(data[i+48:i+50], "little")
        if 56 <= length <= len(data)-i and length % 2 == 0:
            if sum(struct.unpack_from(f"<{length//2}H", data, i)) % 65536 == 0:
                yield i


def volumes(rows, raw, dell, main):
    result, pads = [], []
    bases = []
    for kind, sub, addr, length, crc, label in rows:
        if kind != "Volume" and (kind, sub) != ("File", "Pad"):
            continue
        n = int(length, 16)
        if addr != "N/A":
            start = int(addr, 16)
            data = raw[start:start+n]
        elif kind == "File":
            data = main[0x8a3b68:0x8a3b68+n]
        elif "BDB6C5ED-6BF3-4909-837C-353F6DCBB6A2" in label:
            data, addr = dell, "Dell DXE"
        else:
            require("5C60F367-A505-419A-859E-2A4FF6CA6FE5" in label, "Unknown FV")
            data, addr = main, "Main DXE"
        require(len(data) == n and crc32(data) == int(crc, 16), "A76 CRC32 " + addr)
        if kind == "File":
            require(data[18] == 240 and size(data, 20) == n, "Pad structure")
            pads.append((addr, data))
            continue
        if addr not in ("Main DXE", "Dell DXE"):
            bases.append(start)
        blocks, blocksize, terminator = struct.unpack_from("<IIQ", data, 56)
        require(data[40:44] == b"_FVH" and data[48:50] == b"H\0" and
                int.from_bytes(data[32:40], "little") == n == blocks*blocksize
                and not terminator and sum(struct.unpack_from("<36H", data)) % 65536 == 0,
                "FV header/block map " + addr)
        result.append((addr, length, crc))
    require(bases == PHYSICAL and len(result) == 12 and len(pads) == 8, "FV/pad inventory")
    require(list(header_offsets(raw)) == bases and list(header_offsets(dell)) == [0]
            and list(header_offsets(main)) == [0], "Independent FV census")
    return result, pads


def normalized(rows, delta, remain):
    """Compare the complete A76 trees except for the seven added nodes and known fields."""
    result = []
    skip = []
    for kind, sub, addr, length, crc, label in rows:
        if kind == "File" and any(g in label for g in GUID.values()):
            skip = (["DXE dependency"] if GUID[DRIVER] in label else []) + ["PE32 image", "UI"]
            continue
        if skip:
            require(kind == "Section" and sub == skip.pop(0), "A76 injected sections")
            continue
        if (kind == "Image" or (kind, sub) == ("Region", "BIOS") or
                (kind == "Volume" and (addr == "00950000" or "BDB6C5ED" in label)) or
                (sub == "Volume image" and kind == "Section" and length == "0045E004")):
            crc = ""
        if addr in ("009790A0", "009790B8"):
            length = crc = ""
        if addr in (f"{MAIN+delta:08X}", f"{MAIN+delta+24:08X}"):
            addr = f"{int(addr, 16)-delta:08X}"
        if kind == "Free space" and ((addr == "N/A" and int(length, 16) == remain)
                                     or addr == f"{FREE+delta:08X}"):
            addr = length = crc = ""
        result.append((kind, sub, addr, length, crc, label))
    return result


def audit_pointers(stock, image, old, new, main, rows):
    # Every PEI section has a physical address. Also scan unpacked A76 leaf data.
    pei = rows[next(i for i, r in enumerate(rows) if r[2] == "00E00000" and r[0] == "Volume"):]
    require(all(r[2] != "N/A" for r in pei), "Unmapped PEI section")
    count = 0
    for kind, sub, addr, length, crc, _ in pei:
        if kind == "Section" and sub in ("PE32 image", "TE image", "Compressed"):
            i, n = int(addr, 16), int(length, 16)
            require(i >= 0xe00000 and crc32(stock[i:i+n]) == int(crc, 16), "PEI section")
            if sub == "Compressed":
                require(stock[i+8] == 0, "Encoded PEI requires separate analysis")
            else:
                count += 1
    require(count >= 74, "PEI coverage")
    fit = stock[0xdae100:0xdae2a0]
    require(fit[:8] == b"_FIT_   " and size(fit, 8) == 26 and
            int.from_bytes(stock[-64:-56], "little") == 0xffdae100, "FIT")
    refs = [a.to_bytes(4, "little") for a in (0x2445f0, MAIN, 0xffa445f0, MAIN-0x950000)]

    def scan(data):
        require(all(ref not in data for ref in refs), "Old Main DXE literal found")

    for data in (fit, stock, image, old, new, main):
        scan(data)
    # Cache only if the complete sorted multiset of binary hashes matches A76 stock.
    cache = WORK / "parent.fv.dump"
    if not cache.is_dir():
        # The legacy flat exporter collides on repeated DVAR names in a full SPI.
        # Full-image reports above remain mandatory for both images.
        (WORK / "parent.fv").write_bytes(stock[0x950000:END])
        invoke(EXTRACT, "parent.fv", "unpack", cwd=WORK)
    hashes = []
    for file in cache.glob("*.bin"):
        data = file.read_bytes()
        scan(data)
        require(not list(header_offsets(data)), "Additional embedded FV header")
        hashes.append(digest(data))
    require(digest("".join(sorted(hashes)).encode()) == LEAVES,
            "A76 stock cache mismatch. Move work/parent.fv.dump aside and rerun.")
    nested = sorted(int(r[4], 16) for r in rows if r[1:3] == ["PE32 image", "N/A"])
    recovered = []
    for body in cache.glob("*PE32*body.bin"):
        header = body.with_name(body.name.replace("body.bin", "header.bin"))
        recovered.append(crc32(header.read_bytes()+body.read_bytes()))
    require(len(nested) == 425 and nested == sorted(recovered), "Nested PE32 coverage")
    return count, len(hashes)


def diff(stock, image, shifted, after):
    # A run ends at the first equal byte. Never export either machine's byte values.
    ranges = []
    table = ["spi_first,spi_last_inclusive,bios_first,bios_last_inclusive,bytes"]
    for lo, hi, label in [(DELL, DELL+48, "Dell headers"),
                          (DELL+48, MAIN, "Dell payload / alignment"),
                          (MAIN, shifted, "Dell growth"),
                          (shifted, FREE, "Relocated Main"),
                          (FREE, after, "Former parent free space")]:
        runs = list(re.finditer(b"\x01+", bytes(a != b for a, b in zip(stock[lo:hi], image[lo:hi]))))
        ranges.append(f"| {label} | {lo:08X} | {hi-1:08X} | {len(runs):,} | "
                      f"{sum(m.end()-m.start() for m in runs):,} |")
        for m in runs:
            a, b = lo+m.start(), lo+m.end()-1
            table.append(f"0x{a:08X},0x{b:08X},0x{a-0x800000:06X},0x{b-0x800000:06X},{b-a+1}")
    csv = ("\n".join(table)+"\n").encode()
    (OUT.parent / "byte-ranges.csv").write_bytes(csv)
    return "\n".join(ranges), len(table)-1, digest(csv)


def verify(path, folder, publish):
    stock = intake()
    image = path.read_bytes()
    old, new, main, shifted, after, remain = layout(stock, image, folder)
    for exe, banner in [(EXTRACT, b"NE alpha 76"), (LEGACY, b"0.28.0")]:
        require(banner in subprocess.run([exe], cwd=folder, capture_output=True).stdout, "CLI version")
    before, r = parse(stock, folder, "base.bin")
    now, t = parse(image, folder, "test.bin")
    require(before == now and b"startup ACM" in now[0][0] and b"pad-file" in now[1][0],
            "Parser diagnostics changed")
    delta = shifted-MAIN
    require(len(t) == len(r)+7 and normalized(r, 0, 1775000) == normalized(t, delta, remain),
            "Unexpected A76 tree differences")
    v0, pads = volumes(r, stock, old, main)
    v1, pads2 = volumes(t, image, new, main)
    require(pads == pads2, "Pad contents changed")
    microcodes = [r for r in t if r[0] == "Intel microcode"]
    require(len(microcodes) == 5, "Microcode inventory")
    for _, _, addr, length, crc, _ in microcodes:
        i, n = int(addr, 16), int(length, 16)
        require(0x950090 <= i < i+n <= DELL and stock[i:i+n] == image[i:i+n]
                and crc32(image[i:i+n]) == int(crc, 16), "Microcode identity")
    count, leaves = audit_pointers(stock, image, old, new, main, r)
    require(digest(image) == EXPECTED, "Non-reproducible Stage 5B image")
    print(f"PASS {len(v1)} volumes, {len(pads)} pads, {count} PEI-region executables, delta {delta:#x}")
    if not publish:
        return
    subprocess.run([sys.executable, "-B", HERE / "test_verify.py"], check=True)
    spans, runs, csvhash = diff(stock, image, shifted, after)
    checks = "\n".join(f"| {a} | {n} | {c} | {v1[i][2]} |" for i, (a,n,c) in enumerate(v0))
    report = f"""# Stage 5B offline verification

**PASS for the pinned offline build only. Hardware release remains blocked.**
A76 enumerates 10 physical and
2 nested FFSv2 volumes on each side. An independent signature and header
checksum scan agrees. All 12 pass the 16-bit header checksum,
block-map size and bounds checks. CRC32 below is recomputed over the whole
volume and matched against A76. It is not an embedded signature or a boot test.

- Private output ~out/{OUT.name}~ ({len(image):,} bytes)
- SHA-256 ~{digest(image)}~
- Stock SHA-256 ~{digest(stock)}~
- Real NVRAM write, hardware apply, mock and test profile all zero. Dedicated F2 gate enabled.
- No physical Boot Guard reading, cold/S3 validation or flash authorization.

## Read-only payloads

The pinned production DXE is 21,504 bytes (2,835 bytes EDK2 LZMA).
Stage5B.inf omits the OC, hardware, ReBAR, S3 and MSR assembly modules.
Neither pinned PE contains a WRMSR byte sequence. The verifier checks the
AMI POST GUID and the GUI file GUID inside the driver. See the
[OVMF tests](../p4v2/README.md) for execution evidence and limitations.
All three corruption regression tests passed on this output.

Two separate assemblies reproduced the pinned image SHA-256.
The recorded offline suite passed 174/174 checks in 17 OVMF boots with
zero ASSERTs. Stage 5B accounted for 43/43 checks across normal and Safe Mode
boots. The production GUI launched from a simulated FV2 provider through
the real LoadImage and StartImage services. A simulated AMITSE received
Shift+F2, F1 and all three failure fallbacks. No SetVariable or root-bridge
PCI write attempts, S3 records or hardware apply writes were observed.
These are separate OVMF payload tests. No assembled SPI image was booted.

## Parser and preservation evidence

UEFIExtract NE A76 and the UEFITool 0.28.0 engine via UEFIReplace
(absent GUID, exit 41, no output) each returned byte-identical diagnostics
for stock and candidate. No GUI session was used. Zero new warnings or
truncated volumes. Both retain two free-space notices. A76 still reports
startup ACM without KeyManifest. Legacy still warns about rebuilding a
nonempty pad. All eight pad files compare byte for byte, including the
Main DXE pad at FV +0x8A3B68. A76 added exactly seven file/section nodes.
The other nodes match after accounting for the documented offsets, sizes and CRCs.

| SPI start or nested FV | Hex bytes | Stock CRC32 | Stage 5B CRC32 |
|---|---:|---:|---:|
{checks}

Direct equality covers SPI 0x000000..0x97909F and 0xDAE000..0xFFFFFF.
That includes descriptor, PDR, GbE/MAC, ME 9.1.45.3000, both NVAR banks,
DVAR, all five microcodes from 0x950090, FIT at 0xDAE100, ACM at 0xDE0000 and
all PEI/boot bytes from 0xE00000. Board identity, Service Tag, asset and
OA3/MSDM preservation follows from those comparisons and equality of every
stock byte in both decoded volumes. No identifiers were exported.

## Main DXE relocation

The Dell container starts at BIOS +0x1790A0. Its LZMA-alone header matches
stock (0x5D, 16 MiB dictionary, 0x45E010 decoded bytes). The local encoder
round-trips stock losslessly but produces a different compressed stream.
Main moved from BIOS +0x2445F0 to +0x{shifted-0x800000:06X} (SPI 0x{shifted:08X},
delta +0x{delta:X}, {delta:,} bytes). The entire aligned Main file and its
decoded sections match stock. Main FV SHA-256 ~{digest(main)}~.

No little-endian literal at any byte alignment for BIOS 0x2445F0, SPI 0xA445F0,
mapped 0xFFA445F0 or parent-relative 0xF45F0 occurs in either complete
image, either decoded Dell FV, Main FV, the 26-entry FIT or {leaves:,}
hash-checked A76 parent FV binary extracts. The separate parent export
avoids duplicate DVAR filenames and includes all 425 nested PE32 sections
matched by CRC32 to the complete stock report. A76 reports a missing
Volume Top File on this isolated slice, which excludes the top of flash. The scan covers the low 32 bits of 64-bit
pointers. All {count} PEI-region executable sections map directly into the
scanned SPI bytes and match A76 CRCs. All five compression wrappers there
use type zero. Computed or encoded addresses remain untested. Actual discovery and dispatch order still need hardware evidence.

## Recovered files in BDB6C5ED

Exact FFS state, header checksum, GUID, type, section order, UTF-16LE UI
and PE32 content checked against the production inputs.

| UI | GUID | Type and sections | PE32 SHA-256 |
|---|---|---|---|
| {DRIVER} | {GUID[DRIVER]} | 07 DEPEX, PE32, UI | ~{HASH[DRIVER]}~ |
| {GUI} | {GUID[GUI]} | 09 PE32, UI | ~{HASH[GUI]}~ |

Driver DEPEX (36 bytes) ~{DEPEX.hex(' ')}~. GUI has no DEPEX.
Dell free space fell from 1,775,000 to **{remain:,} bytes**.
Physical parent free space fell from 1,360,632 to **{END-after:,} bytes**.

## Exact binary differences

Inclusive hexadecimal SPI ranges below partition the edited span.
The local [byte-range table](out/byte-ranges.csv) lists all {runs:,} changed
runs split at region boundaries, with SPI and BIOS offsets and no byte values.
Regenerate it with ~python build/p5v2/verify.py~. CSV SHA-256 ~{csvhash}~.

| Span | First | Last | Runs | Changed bytes |
|---|---:|---:|---:|---:|
{spans}
"""
    (HERE / "Phase5B-Verification.md").write_bytes(report.replace("~", chr(96)).encode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--candidate", type=Path)
    args = parser.parse_args()
    WORK.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        verify(args.candidate or OUT, Path(tmp), args.candidate is None)
