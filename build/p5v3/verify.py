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
                  PE, HASH, BASE, SPLIT, PRIVATE, REGIONS, PRIVATE_HASH, RELEASE_HASH,
                  CLEAN_HASH, private_input, merge, DELL, MAIN, END, FREE, intake, require, digest)

# Reproducibility pin for the approved input set and local BaseTools version.
APPROVED_5B = "a05ef5e109fb822dedbb1467240e689f05f67c9fd1a5184211a6e1b3031d0bea"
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


def module(fv, pos, name, folder, stage):
    file, end = ffs(fv, pos, GUID[name], 7 if name == DRIVER else 9)
    sections = []
    i = 24
    while i < len(file):
        n = size(file, i)
        require(4 <= n <= len(file)-i, "Section length")
        sections.append((file[i+3], file[i+4:i+n]))
        i = (i+n+3) & ~3
    pe = PE[stage][name].read_bytes()
    expected = [(19, DEPEX)] if name == DRIVER else []
    expected += [(16, pe), (21, (name+"\0").encode("utf-16le"))]
    require(sections == expected and digest(sections[-2][1]) == HASH[stage][name], name)
    (folder / (name+".ffs")).write_bytes(file)
    (folder / (name+".efi")).write_bytes(sections[-2][1])
    return end


def layout(stock, image, folder, stage):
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
        pos = module(new, pos, name, folder, stage)
    require(new[pos:] == old[pos:], "Dell tail")
    return old, new, main, shifted, after, len(new)-pos


def invoke(*args, cwd, status=0):
    p = subprocess.run(args, cwd=cwd, capture_output=True)
    require(p.returncode == status, f"{Path(args[0]).name} exit {p.returncode}")
    return p.stdout, p.stderr


def parse(raw, folder, name, clean):
    path = folder / name
    # Feed the real file length to the CLI. Internally use SPI addresses.
    offset = BASE if clean else 0
    path.write_bytes(raw[offset:])
    ne = invoke(EXTRACT, name, "report", cwd=folder)
    # Invoke the 0.28 parser with an absent GUID. Never rebuild a stock pad.
    legacy = invoke(LEGACY, name, "00000000-0000-0000-0000-000000000000",
                    "10", PE["5b"][GUI], "-o", "unused.bin", cwd=folder, status=41)
    require(b"No replacements" in legacy[0] and not (folder/"unused.bin").exists(),
            "Legacy parser no-op")
    rows = []
    for line in (folder/(name+".report.txt")).read_text(encoding="utf8").splitlines()[1:]:
        fields = [s.strip() for s in line.split("|", 5)]
        require(len(fields) == 6, "A76 row")
        if offset and fields[2] != "N/A":
            fields[2] = f"{int(fields[2], 16)+offset:08X}"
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


def volumes(rows, raw, dell, main, clean):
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
    physical = sorted(PHYSICAL + ([0x890000] if clean else []))
    require(bases == physical and len(result) == len(physical)+2 and len(pads) == 8, "FV/pad inventory")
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



def audit(stock, image, stage, folder, clean):
    if clean:
        require(len(image) == BASE and image[:SPLIT-BASE] == stock[:SPLIT-BASE],
                "Factory BIOS prefix changed")
        # Zero padding is only for the verifier's address arithmetic.
        stock, image = bytes(BASE)+stock, bytes(BASE)+image
    old, new, main, shifted, after, remain = layout(stock, image, folder, stage)
    before, r = parse(stock, folder, "base.bin", clean)
    now, t = parse(image, folder, "test.bin", clean)
    require(before == now and b"startup ACM" in now[0][0] and b"pad-file" in now[1][0],
            "Parser diagnostics changed")
    delta = shifted-MAIN
    require(len(t) == len(r)+7 and normalized(r, 0, 1775000) == normalized(t, delta, remain),
            "Unexpected A76 tree differences")
    v0, pads = volumes(r, stock, old, main, clean)
    v1, pads2 = volumes(t, image, new, main, clean)
    require(pads == pads2, "Pad contents changed")
    microcodes = [row for row in t if row[0] == "Intel microcode"]
    require(len(microcodes) == 5, "Microcode inventory")
    for _, _, addr, length, crc, _ in microcodes:
        i, n = int(addr, 16), int(length, 16)
        require(0x950090 <= i < i+n <= DELL and stock[i:i+n] == image[i:i+n]
                and crc32(image[i:i+n]) == int(crc, 16), "Microcode identity")
    count, leaves = audit_pointers(stock, image, old, new, main, r)
    full = image[BASE:] if clean else image
    expected = RELEASE_HASH[stage] if clean else (PRIVATE_HASH if stage == "5c" else APPROVED_5B)
    require(digest(full) == expected, "Pin mismatch")
    title = f"Stage {stage.upper()} " + ("factory region" if clean else "private merge")
    print(f"PASS {title}, {len(v1)} volumes, {len(pads)} pads, {count} PEI executables, delta {delta:#x}")
    return (f"| {title} | {len(v1)}/{len(v1)} | 8/8 | 5/5 | 0 | +0x{delta:X} | "
            f"{remain:,} | {END-after:,} |", v0, v1, count, leaves)


def verify(directory, regions_only, publish):
    rows, details, inputs, outputs = [], [], [], []
    for exe, banner in [(EXTRACT, b"NE alpha 76"), (LEGACY, b"0.28.0")]:
        require(banner in subprocess.run([exe], cwd=WORK, capture_output=True).stdout, "CLI version")
    for stage, dest in REGIONS.items():
        factory = intake(stage)
        candidate = (directory / dest.name).read_bytes()
        with tempfile.TemporaryDirectory(dir=WORK) as folder:
            row, base, modified, count, leaves = audit(factory, candidate, stage, Path(folder), True)
        rows.append(row)
        outputs.append(f"| {dest.name} | {len(candidate):,} | ~{digest(candidate)}~ |")
        for name in (DRIVER, GUI):
            inputs.append(f"| {stage.upper()} | {name} | {GUID[name]} | ~{HASH[stage][name]}~ |")
        details.append((stage, "8 MiB", base, modified))
        if regions_only:
            continue
        stock = private_input()
        merged = merge(stock, candidate, stage)
        require(merged[:SPLIT] == stock[:SPLIT] and merged[SPLIT:] == candidate[SPLIT-BASE:],
                "Independent merge comparison")
        if stage == "5c":
            saved = (directory / PRIVATE.name).read_bytes()
            require(saved == merged, "Private image differs from independent merge")
            outputs.append(f"| {PRIVATE.name} | {len(saved):,} | ~{digest(saved)}~ |")
        with tempfile.TemporaryDirectory(dir=WORK) as folder:
            row, base, modified, count, leaves = audit(stock, merged, stage, Path(folder), False)
        rows.append(row)
        details.append((stage, "16 MiB", base, modified))
    if not publish or regions_only:
        return
    subprocess.run([sys.executable, "-B", HERE / "test_verify.py"], check=True)
    subprocess.run([sys.executable, "-B", HERE / "privacy.py"], check=True)
    checks = []
    for stage, size_label, base, modified in details:
        checks += [f"| {stage.upper()} | {size_label} | {addr} | {length} | {crc} | {modified[i][2]} |"
                   for i, (addr, length, crc) in enumerate(base)]
    report = f"""# T5810 A34 Stage 5C NoTBU verification

**Offline only. No physical validation, flashing or release upload.**
The native GUI enables NVRAM. The native driver enables NVRAM, hardware
apply and F2. Both use production profile zero. [OVMF coverage](../p4v3/README.md)
and [GUI behavior](../p3v2/README.md) are separate from ROM verification.

## Reproducible outputs

| File in ignored out/ | Bytes | SHA-256 |
|---|---:|---|
{chr(10).join(outputs)}

The builder assembles each region twice and requires exact equality before
promotion. Verification checks independent pins for both regions and both
merges. The 5B merge in memory matches the approved SPI hash ~{APPROVED_5B}~.
All three corruption regression groups passed. See [usage and limitations](README.md).

## Privacy and preservation

Only the two 8 MiB files are release candidates. Both derive from clean A34
SHA-256 ~{CLEAN_HASH}~ plus the pinned EFI payloads and BaseTools.
~privacy.py~ reproduced both files byte for byte in an empty temporary
tree containing the builder, spec, clean payload and four EFI inputs.
BaseTools ran from the local toolchain. No owner backup was present in
that tree. Both owner CLI tests preserved a synthetic prefix and refused
to overwrite an existing merged file. The entire factory region
outside BIOS +0x1790A0 through +0x5ADFFF is identical, including the complete
factory first 0xB0000 bytes. Within the change window the verifier checks
the decompressed Dell prefix and erased tail, the two recovered FFS files,
the identical Main container and decoded contents, and erased parent tail.
No byte was sourced from the owner's protected prefix. Common firmware
and erased bytes can of course have equal values in unrelated inputs.

Both reference merges copy SPI 0x000000 through 0x8AFFFF unchanged. Direct
comparison through 0x97909F also covers the descriptor, GbE, ME 9.1.45.3000,
identity, licensing, variable stores and stock microcode area. Equality
from 0xDAE000 through the end covers FIT, startup ACM and PEI. No board
identifiers are exported. Never distribute a 16 MiB merge.

## Independent verification

UEFIExtract NE A76 and UEFIReplace 0.28.0 (absent GUID, no replacement)
returned identical diagnostics to each corresponding baseline. The stock
pad warning and startup ACM notice remain. Exactly seven new tree nodes
are allowed. All headers, lengths, block maps and recomputed A76 CRC32s
pass. Factory A34 has an additional FV at BIOS +0x090000. The board dump
has 10 physical and two nested volumes. All eight pad files match.

| Image | FVs | Pads | Microcodes | New warnings | Main shift | Dell free B | Parent free B |
|---|---:|---:|---:|---:|---:|---:|---:|
{chr(10).join(rows)}

Main originally starts at BIOS +0x2445F0. No direct old-start literals
were found in the images, decoded volumes, FIT or {leaves:,} hash-checked
parent exports. Coverage includes 425 nested PE32 sections and {count}
PEI executables. Computed references and real dispatch order remain untested.

## Extracted FFS in BDB6C5ED

| Stage | UI | FFS GUID | PE32 SHA-256 |
|---|---|---|---|
{chr(10).join(inputs)}

Both driver files have type 07 and exact 36-byte DXE DEPEX
~{DEPEX.hex(" ")}~, PE32 and UTF-16LE UI. Both applications have type 09,
PE32 and UI only. FFS checksums, erase state and alignment pass.

## Volume CRC32 cross-check

Addresses use SPI coordinates even for the factory region. Lengths are hex.

| Stage | File | FV | Bytes | Stock | Candidate |
|---|---|---|---:|---:|---:|
{chr(10).join(checks)}
"""
    (HERE / "Phase5-NoTBU-Verification.md").write_bytes(report.replace("~", chr(96)).encode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--candidate", type=Path)
    parser.add_argument("--regions-only", action="store_true")
    args = parser.parse_args()
    WORK.mkdir(exist_ok=True)
    verify(args.candidate or OUT, args.regions_only, args.candidate is None)
