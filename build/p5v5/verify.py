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
from spec import (HERE, WORK, OUT, EXTRACT, LEGACY, DRIVER, GUI, PATCH, PATCH_HASH, GUID, DEPEX,
                  PE, HASH, BASE, SPLIT, PRIVATE, REGIONS, PRIVATE_HASH, RELEASE_HASH,
                  CLEAN_HASH, private_input, merge, DELL, MAIN, END, FREE, intake, require, digest)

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
    try:
        data = lzma.decompress(file[48:], format=lzma.FORMAT_ALONE)
    except lzma.LZMAError as exc:
        raise ValueError("Invalid LZMA container") from exc
    require(len(data) == base+length and size(data, 0) == base-4 and data[3] == 25
            and size(data, base-4) == length+4 and data[base-1] == 23, "FV section")
    return data[:base], data[base:], end


def module(fv, pos, name, folder, stage):
    if name == PATCH:
        file, end = ffs(fv, pos, GUID[name], 2)
        require(len(file) == 0x881c and file[24:28] == bytes.fromhex("04880019")
                and digest(file[28:]) == PATCH_HASH, "306F2 raw FFS")
        return end
    file, end = ffs(fv, pos, GUID[name], 7 if name == DRIVER else 9)
    sections = []
    i = 24
    while i < len(file):
        n = size(file, i)
        require(4 <= n <= len(file)-i, "Section length")
        sections.append((file[i+3], file[i+4:i+n]))
        i = (i+n+3) & ~3
    pe = PE[stage][name].read_bytes()
    if name == DRIVER:
        require(UUID(GUID[PATCH]).bytes_le in pe and
                UUID("3FDDA605-A76E-4F46-AD29-12F4531B3D08").bytes_le in pe, "MP and FV linkage")
        start = pe.find(bytes.fromhex("60 be 11111111 b801000000 0fa2 3df2060300"))
        code = pe[start:start+160]
        require(start >= 0 and code.count(bytes.fromhex("81f950010000")) == 2
                and bytes.fromhex("6131c0c3 bbe8030000 f390 0f32 85d2 7905 4b 75f5 85d2 c3") in code,
                "IA32 guarded mailbox replay")
    expected = [(19, DEPEX)] if name == DRIVER else []
    expected += [(16, pe), (21, (name+"\0").encode("utf-16le"))]
    require(sections == expected and digest(sections[-2][1]) == HASH[stage][name], name)
    (folder / (name+".ffs")).write_bytes(file)
    (folder / (name+".efi")).write_bytes(sections[-2][1])
    return end


def audit_fit(stock, image):
    # All addresses here are SPI offsets. The first FFS header and MPDT stay put.
    m, f = 0x950090, 0xdae100
    require(len(image) == len(stock) == 2*BASE and stock[:m] == image[:m]
            and stock[0x977090:DELL] == image[0x977090:DELL]
            and stock[END:f] == image[END:f] and stock[f+96:] == image[f+96:],
            "Protected SPI bytes including ACM, FIT tail, PEI and MPDT")
    table = image[f:f+416]
    require(table[:14] == b"_FIT_   \x1a\0\0\0\0\x01" and table[14] == 128
            and not sum(table) % 256 and table[80:336] == b"\xff"*256
            and int.from_bytes(table[336:344], "little") == 0xffde0000
            and table[350] == 2 and image[-64:-56] == bytes.fromhex("00e1daff00000000"),
            "FIT header, checksum, pointer or ACM")
    require(digest(stock[m:m+0x8800]) == PATCH_HASH, "OEM update")
    for slot, (sig, rev, n) in enumerate([
            (0x306f1, 0x14, 0x8800), (0x306f0, 0xffff0017, 0x6c00),
            (0x406f1, 0x0b000038, 0x7800), (0x406f0, 0x14, 0x7c00)], 1):
        entry = table[16*slot:16*(slot+1)]
        require(entry == struct.pack("<QII", 0xff000000+m, 0, 0x10100), "FIT type 1")
        patch = image[m:m+n]
        h = struct.unpack_from("<12I", patch)
        require(patch == stock[m+0x8800:m+0x8800+n] and h[0:2] == (1, rev)
                and h[3] == sig and h[5:9] == (1, 0xef, n-48, n)
                and not sum(struct.unpack(f"<{n//4}I", patch)) % (1 << 32),
                f"Update {sig:x}")
        m += n
    require(image[m:0x977090] == b"\xff"*0x8800, "Early update residue")


def diagnostics(parser, modified):
    (out, err), legacy = parser
    lines = out.splitlines()
    updates = [line for line in lines if b"| Microcode |" in line]
    sigs = [b"000306F1", b"000306F0", b"000406F1", b"000406F0"]
    if not modified:
        sigs.insert(0, b"000306F2")
    require(len(updates) == len(sigs) and all(sig in line for sig, line in zip(sigs, updates)),
            "A76 FIT listing")
    addresses = ([0xff950090, 0xff958890, 0xff95f490, 0xff966c90] if modified else
                 [0xff950090, 0xff958890, 0xff961090, 0xff967c90, 0xff96f490])
    require(all(line.startswith(f"{addr:016X}h".encode()) for addr, line in zip(addresses, updates))
            and sum(b"| Empty |" in line for line in lines) == 15 + int(modified)
            and sum(line.startswith(b"_FIT_ ") and (b"C1h" if modified else b"00h") in line
                    for line in lines) == 1, "A76 FIT slots")
    # All diagnostics, including stderr and the full legacy output, must match.
    return ([line for line in lines if line not in updates and not line.startswith(b"_FIT_ ")
             and b"| Empty |" not in line], err, legacy)


def layout(stock, image, folder, stage):
    audit_fit(stock, image)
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
    require(new[pos+28:pos+28+0x8800] == stock[0x950090:0x958890], "Stock relocation")
    pos = module(new, pos, PATCH, folder, stage)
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
                    "10", PE["5c"][GUI], "-o", "unused.bin", cwd=folder, status=41)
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
    """Compare the complete A76 trees except for the injected and separately audited nodes and known fields."""
    result = []
    skip = []
    for kind, sub, addr, length, crc, label in rows:
        if kind == "Intel microcode":
            continue
        if kind == "Padding" and addr in ("00977090", "0096E890"):
            continue
        if addr in ("00950078", "00DAE000", "00DAE100"):
            crc = ""
        if kind == "File" and GUID[PATCH] in label:
            skip = ["Raw"]
            continue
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
    require(diagnostics(before, False) == diagnostics(now, True) and b"startup ACM" in now[0][0] and b"pad-file" in now[1][0],
            "Parser diagnostics changed")
    delta = shifted-MAIN
    require(len(t) == len(r)+9 and normalized(r, 0, 1775000) == normalized(t, delta, remain),
            "Unexpected A76 tree differences")
    v0, pads = volumes(r, stock, old, main, clean)
    v1, pads2 = volumes(t, image, new, main, clean)
    require(pads == pads2, "Pad contents changed")
    microcodes = [row for row in t if row[0] == "Intel microcode"]
    require(len(microcodes) == 5, "Microcode inventory")
    require([x[2] for x in microcodes] == ["00950090", "00958890", "0095F490", "00966C90", "N/A"]
            and microcodes[-1][3:5] == ["00008800", "72998099"], "Early and late inventory")
    for _, _, addr, length, crc, _ in microcodes[:-1]:
        i, n = int(addr, 16), int(length, 16)
        require(0x950090 <= i < i+n <= DELL and stock[i+0x8800:i+0x8800+n] == image[i:i+n]
                and crc32(image[i:i+n]) == int(crc, 16), "Microcode identity")
    count, leaves = audit_pointers(stock, image, old, new, main, r)
    full = image[BASE:] if clean else image
    expected = RELEASE_HASH[stage] if clean else PRIVATE_HASH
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
    report = f"""# T5810 A34 Stage 5C WithTBU (GUI Fix) verification

**Offline-verified / pending physical T5810 bench testing. No physical validation, flashing or release upload.**
The native GUI (~build/p3v3/T5810Gui-Active.efi~) enables NVRAM and exposes
interactive locked-v3 ~TbuV3Enabled~ control directly in Setup. The frozen
native driver (~build/p4v4/T5810ModInitDxe-WithTBU.efi~) enables NVRAM,
hardware apply, F2, and configurable v3 TBU. Both use production profile zero.
[DXE OVMF coverage](../p4v4/README.md) and [GUI OVMF coverage](../p3v3/README.md)
are separate from ROM verification.

## Reproducible outputs

| File in ignored out/ | Bytes | SHA-256 |
|---|---:|---|
{chr(10).join(outputs)}

The full verifier passed all three corruption groups. Assembly compares
two fresh builds. An isolated factory-only rebuild with no owner dump
reproduced the 8 MiB file using A34 ~{CLEAN_HASH}~, two pinned EFI files
and BaseTools. An independent merge retained SPI 000000..8AFFFF,
including descriptor, ME, GbE, board data and NVRAM. The synthetic owner
test passed and refused overwrite. No private prefix bytes are sourced
for the factory output. Only the private output includes owner data.

## Early load and recovery

The 26-slot FIT has C_V set, checksum byte C1h and sum zero. Slots
1..4 match the contiguous records below. Slot 5 is erased. Slots 6..25,
the pointer, MPDT, startup ACM and PEI are byte-identical. Each update
has a zero dword sum. The 306F2 update is absent from both early paths.
Its complete 34,816 bytes are in the Dell freeform FFS ~{GUID[PATCH]}~,
one RAW section with SHA-256 ~{PATCH_HASH}~. Original and extracted
bytes match. The other four patches match the original bytes exactly.

| CPUID | New BIOS offset | Revision |
|---|---|---|
|306F1|150090|14|
|306F0|158890|FFFF0017|
|406F1|15F490|0B000038|
|406F0|166C90|14|

## Verified caveats

- **Unlocked Haswell-EP v3 (0x306F2):** Unlocked v3 CPUs share CPUID 0x306F2,
  so early microcode removal in WithTBU affects them before DXE while the driver
  skips unlocked v3 SKUs (only locked v3 runs TBU/late-load). Recommend
  **Stage 5C-NoTBU** (~build/p5v3/~) for unlocked v3 CPUs; a future follow-up
  can late-load stock 0x306F2 on unlocked v3 CPUs if needed.
- **GUI TBU flag behavior (RESOLVED in ~build/p3v3/~):** ~T5810Gui-Active.efi~
  now exposes ~TbuV3Enabled~ as an editable control on locked Haswell-EP v3
  (hidden/disabled on v4 and unlocked CPUs), preserves it across ~F9~ profile
  edits/saves/loads and ~F10~ commits (v0201 240-byte CRC32 layout), displays
  live ~MSR 0x8B~ / TBU status, and warns when ~TbuV3Enabled == 1~ while C3/C6
  reporting is enabled. The offline ~tbu_profile.py~ workaround is no longer required.

OFF and Safe Mode are late recovery paths on eligible locked v3 CPUs.
There is no physical evidence of an unlock, early boot, AP recovery on S3,
or actual frequencies. See the [audit](../p4v4/tbu-static-notes.md) and
[hardware hold](HARDWARE-BRINGUP.md).

## Parser and placement checks

UEFIExtract NE A76 and UEFIReplace 0.28 no-op diagnostics match stock
after separating the changed FIT listing. The existing pad warning
and startup ACM notice remain. The extra factory FV is at BIOS +090000.
The Main DXE compressed file and its full decoded contents match stock.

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

The type 07 driver has the extended 90-byte DXE DEPEX for variable, MP, CPU and SMBIOS services
~{DEPEX.hex(" ")}~, PE32 and UTF-16LE UI. The GUI has type 09,
PE32 and UI only. FFS checksums, erase state and alignment pass.
The driver contains the MP and RAW file GUIDs and the IA32 replay
signature with two mailbox checks and a bounded 1,000-iteration poll.

## Volume CRC32 cross-check

Addresses use SPI coordinates even for the factory region. Lengths are hex.

| Stage | File | FV | Bytes | Stock | Candidate |
|---|---|---|---:|---:|---:|
{chr(10).join(checks)}
"""
    (HERE / "Phase5-WithTBU-GuiFix-Verification.md").write_bytes(report.replace("~", chr(96)).encode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--candidate", type=Path)
    parser.add_argument("--regions-only", action="store_true")
    args = parser.parse_args()
    WORK.mkdir(exist_ok=True)
    verify(args.candidate or OUT, args.regions_only, args.candidate is None)
