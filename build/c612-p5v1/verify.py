"""Independently verify C612 Stage 5A images and their exact change boundaries."""
import csv
from dataclasses import dataclass
from itertools import groupby
import lzma
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
from zlib import crc32

from spec import (BASE, BOARDS, DELL, DELL_FFS, DELL_FREE, DELL_GUID, DELL_TAIL, END,
                  EXTRACT, FULL, LZMA_GUID, MAIN, MAIN_FFS, MAIN_GUID, PARENT,
                  PARENT_GUID, WORK, descriptor_host, digest, output_directory, parser,
                  production, require, source)

FIT, ACM = 0xDAE100, 0xDE0000
MICROCODES = (
    (0x950090, 0x306F2, 0x43, 0x8800),
    (0x958890, 0x306F1, 0x14, 0x8800),
    (0x961090, 0x306F0, 0xFFFF0017, 0x6C00),
    (0x967C90, 0x406F1, 0x0B000038, 0x7800),
    (0x96F490, 0x406F0, 0x14, 0x7C00),
)
PHYSICAL = (0x800000, 0x840000, 0x880000, 0x8B0000, 0x8F0000, PARENT,
            END, 0xDBE000, 0xDDF000, 0xE00000)


@dataclass(frozen=True)
class Layout:
    dell: bytes
    main: bytes
    main_start: int
    parent_free_start: int
    dell_free: int


def u24(data, position):
    return int.from_bytes(data[position:position+3], "little")


def image_paths(board, folder):
    return (folder / (board.stem + "-Bios8M.bin"), folder / (board.stem + "-Full16M.bin"))


def base_aligned(raw):
    return raw if len(raw) == FULL else bytes(BASE) + raw


def read_ffs(data, start, guid, kind):
    end = start + u24(data, start+20)
    file = data[start:end]
    require(len(file) >= 24 and end <= len(data), "Truncated FFS")
    require(file[:16] == guid.bytes_le, "Unexpected FFS GUID")
    require(file[17:20] == bytes((0xAA, kind, 0)) and file[23] == 0xF8 and
            (sum(file[:17])+sum(file[18:23])) % 256 == 0, "FFS header checksum, kind or state")
    aligned = (end + 7) & ~7
    require(aligned <= len(data) and data[end:aligned] == b"\xff"*(aligned-end), "FFS alignment")
    return file, aligned


def decode_container(raw, position, guid, prefix_length, expected_size):
    file, end = read_ffs(raw, position, guid, 0x0B)
    require(file[27] == 2 and u24(file, 24) == len(file)-24 and file[28:44] == LZMA_GUID.bytes_le
            and file[44:53] == bytes.fromhex("18000100 5d00000001"), "GUIDed LZMA section header")
    decoded_size = prefix_length + expected_size
    require(int.from_bytes(file[53:61], "little") == decoded_size, "GUIDed LZMA output length")
    decoder = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE, memlimit=64 << 20)
    data = decoder.decompress(file[48:], max_length=decoded_size+1)
    require(decoder.eof and not decoder.unused_data and len(data) == decoded_size,
            "Incomplete or trailing LZMA data")
    require(u24(data, 0) == prefix_length-4 and data[3] == 0x19 and
            u24(data, prefix_length-4) == expected_size+4 and data[prefix_length-1] == 0x17,
            "Nested FV section bounds")
    return data[:prefix_length], data[prefix_length:], end


def nvme_binding_version(pe):
    header, = struct.unpack_from("<I", pe, 0x3C)
    require(pe[header:header+4] == b"PE\0\0", "NVMe PE signature")
    machine, count = struct.unpack_from("<HH", pe, header+4)
    optional, = struct.unpack_from("<H", pe, header+20)
    require(machine == 0x8664, "NVMe X64 architecture")
    sections = {}
    for index in range(count):
        name, length, address, _, offset = struct.unpack_from(
            "<8sIIII", pe, header+24+optional+index*40)
        sections[name.rstrip(b"\0")] = length, address, offset
    size, lo, _ = sections[b".text"]
    length, _, offset = sections[b".data"]
    versions = []
    for position in range(offset, offset+length-47, 8):
        a, b, c, version = struct.unpack_from("<QQQI", pe, position)
        if version and all(lo <= pointer < lo+size for pointer in (a, b, c)) and \
                pe[position+28:position+48] == bytes(20):
            versions.append(version)
    require(versions == [0x10], "NVMe production DriverBinding.Version")


def read_payload(fv, start, payload, extract):
    file, end = read_ffs(fv, start, payload.guid, payload.kind)
    sections = []
    position = 24
    while position < len(file):
        length = u24(file, position)
        require(4 <= length <= len(file)-position, "Injected section size")
        sections.append((file[position+3], file[position+4:position+length]))
        stop = position + length
        position = (stop + 3) & ~3
        require(not any(file[stop:position]), "Injected section alignment")
    types = ([0x13] if payload.depex else []) + [0x10, 0x15]
    require([kind for kind, _ in sections] == types, "Injected section type/order")
    if payload.depex:
        require(sections[0][1] == payload.depex, "Injected DEPEX mismatch")
    pe = sections[-2][1]
    require(pe == payload.pe, "Injected PE32 mismatch")
    require(sections[-1][1] == (payload.name + "\0").encode("utf-16le"), "Injected UI mismatch")
    if payload.name == "C612NvmExpressDxe":
        nvme_binding_version(pe)
    if extract:
        (extract / (payload.name + ".ffs")).write_bytes(file)
        (extract / (payload.name + ".efi")).write_bytes(pe)
        if payload.depex:
            (extract / (payload.name + ".depex.bin")).write_bytes(sections[0][1])
    return end


def verify_fit(raw):
    table = raw[FIT:FIT+26*16]
    require(raw[-64:-56] == struct.pack("<Q", 0xFFDAE100) and
            table[:16] == b"_FIT_   \x1a\0\0\0\0\x01\0\0", "Stock FIT pointer and C_V=0 header")
    for slot, (address, signature, revision, size) in enumerate(MICROCODES, 1):
        require(struct.unpack_from("<Q", table, slot*16)[0] == 0xFF000000+address
                and (table[slot*16+14] & 0x7F) == 1, "Stock early microcode FIT mapping")
        patch = raw[address:address+size]
        header = struct.unpack_from("<12I", patch)
        require(header[:2] == (1, revision) and header[3] == signature and header[8] == size
                and sum(struct.unpack(f"<{size//4}I", patch)) % (1 << 32) == 0,
                "Stock early microcode structure/checksum")
    require(any(struct.unpack_from("<Q", table, index*16)[0] == 0xFFDE0000
                and (table[index*16+14] & 0x7F) == 2 for index in range(1, 26)),
            "Stock Startup ACM FIT mapping")


def audit_binary(board, baseline, candidate, payloads, extract=None):
    require(len(baseline) in (BASE, FULL) and len(candidate) == len(baseline), "Image size")
    stock, image = base_aligned(baseline), base_aligned(candidate)
    regions = (
        ("Descriptor", 0, 0x1000), ("PDR", 0x1000, 0x11000), ("GbE", 0x11000, 0x15000),
        ("ME", 0x15000, BASE), ("NVAR banks", BASE, 0x880000),
        ("Dell DVAR", 0x890000, 0x89E000), ("FIT", FIT, FIT+26*16),
        ("Startup ACM", ACM, ACM+0x8000), ("PEI", 0xE00000, FULL),
    )
    for name, start, end in regions:
        require(stock[start:end] == image[start:end], name + " preservation")
    if len(baseline) == FULL:
        require(descriptor_host(image) == descriptor_host(stock), "Flash Descriptor Host mask")
        me = image[0x15000:BASE]
        manifests = [struct.unpack_from("<4H", me, match.start()+8)
                     for match in re.finditer(rb"\$MN2", me) if match.start()+16 <= len(me)]
        require(manifests and set(manifests) == {(9, 1, 45, 3000)}, "Stock ME version")
    for address, _, _, size in MICROCODES:
        require(stock[address:address+size] == image[address:address+size], "Early microcode preservation")
    verify_fit(image)
    require(image[:DELL] == stock[:DELL] and image[END:] == stock[END:], "Outside parent mutation span")

    prefix, old, main_original = decode_container(stock, DELL, DELL_FFS, 16, 0x45E000)
    next_prefix, dell, main_start = decode_container(image, DELL, DELL_FFS, 16, 0x45E000)
    require(prefix == next_prefix and main_original == MAIN and main_start > MAIN, "Dell container layout")
    main_prefix, main, main_end = decode_container(image, main_start, MAIN_FFS, 0x10000, 0x996000)
    old_prefix, old_main, old_end = decode_container(stock, MAIN, MAIN_FFS, 0x10000, 0x996000)
    require(old_end == board.parent_free_start and main_prefix == old_prefix and main == old_main
            and image[main_start:main_end] == stock[MAIN:old_end], "Main DXE byte identity")
    require(main_end <= END and image[main_end:END] == b"\xff"*(END-main_end), "Physical parent erased tail")
    require(dell[:DELL_TAIL] == old[:DELL_TAIL] and
            old[DELL_TAIL:] == b"\xff"*DELL_FREE, "Decompressed Dell stock data")
    position = DELL_TAIL
    for payload in payloads:
        position = read_payload(dell, position, payload, extract)
    require(dell[position:] == b"\xff"*(len(dell)-position), "Decompressed Dell erased tail")
    refs = (MAIN, MAIN-BASE, 0xFF000000+MAIN, MAIN-PARENT)
    for data in (stock[0x8B0000:], image[0x8B0000:], old, dell, main):
        require(all(struct.pack("<I", ref) not in data for ref in refs), "Direct old Main location literal")
    return Layout(dell, main, main_start, main_end, len(dell)-position)


def parse_a76(raw, folder):
    folder.mkdir(parents=True)
    (folder / "image.bin").write_bytes(raw)
    run = subprocess.run([EXTRACT, "image.bin", "report"], cwd=folder, capture_output=True)
    require(run.returncode == 0, "UEFIExtract report failed")
    (folder / "diagnostics.txt").write_bytes(run.stdout + run.stderr)
    require(not re.search(rb"truncat", run.stdout + run.stderr, flags=re.I), "UEFIExtract truncation")
    rows = []
    bias = FULL-len(raw)
    report = folder / "image.bin.report.txt"
    for line in report.read_text(encoding="utf-8").splitlines()[1:]:
        row = [part.strip() for part in line.split("|", 5)]
        require(len(row) == 6, "UEFIExtract report row")
        if row[2] != "N/A":
            row[2] = f"{int(row[2], 16)+bias:08X}"
        rows.append(tuple(row))
    require(rows, "Empty UEFIExtract report")
    return (run.stdout, run.stderr), rows


def check_fv_header(volume):
    size = len(volume)
    header = int.from_bytes(volume[48:50], "little")
    require(volume[40:44] == b"_FVH" and 64 <= header <= size and header % 2 == 0
            and int.from_bytes(volume[32:40], "little") == size and
            sum(struct.unpack_from(f"<{header//2}H", volume)) % 65536 == 0, "FV header checksum or length")
    covered = 0
    for offset in range(56, header-7, 8):
        count, length = struct.unpack_from("<II", volume, offset)
        if count == length == 0:
            require(covered == size, "FV block map coverage")
            return
        require(count and length, "FV invalid block map")
        covered += count * length
    raise ValueError("FV missing block map terminator")


def header_offsets(data):
    for signature in re.finditer(rb"_FVH", data):
        start = signature.start()-40
        if start < 0 or start+64 > len(data):
            continue
        size, = struct.unpack_from("<Q", data, start+32)
        header, = struct.unpack_from("<H", data, start+48)
        if size > len(data)-start or not 64 <= header <= size or header % 2:
            continue
        if sum(struct.unpack_from(f"<{header//2}H", data, start)) % 65536 == 0:
            yield start


def fv_inventory(board, raw, rows, layout):
    normalized = base_aligned(raw)
    physical, pads, nested = [], {}, []
    nested_guid = None
    for kind, subtype, address, length, crc, label in rows:
        if kind != "Volume" and (kind, subtype) != ("File", "Pad"):
            continue
        size = int(length, 16)
        if address != "N/A":
            start = int(address, 16)
            data = normalized[start:start+size]
        elif kind == "File":
            require(nested_guid == MAIN_GUID, "Unexpected nested padding")
            start = board.pads[0][0]
            data = layout.main[start:start+size]
        else:
            guid = next((guid for guid in (DELL_GUID, MAIN_GUID) if str(guid).upper() in label.upper()), None)
            require(guid is not None, "Unexpected nested FV")
            data = layout.dell if guid == DELL_GUID else layout.main
        require(len(data) == size and crc32(data) == int(crc, 16), "A76 FV/padding size or CRC")
        if kind == "File":
            require(start not in pads and data[18] == 0xF0 and u24(data, 20) == size, "Stock padding structure")
            pads[start] = data
        else:
            check_fv_header(data)
            if address == "N/A":
                nested_guid = guid
                nested.append(guid)
            else:
                physical.append(start)
                if start == PARENT:
                    require(PARENT_GUID.bytes_le in data[:0x78], "Stock parent FV GUID")
    require(tuple(physical) in (PHYSICAL, tuple(sorted((*PHYSICAL, 0x890000)))) and
            nested == [DELL_GUID, MAIN_GUID], "Physical/nested FV inventory")
    require(list(header_offsets(normalized)) == physical and list(header_offsets(layout.dell)) == [0]
            and list(header_offsets(layout.main)) == [0], "Independent FV header census")
    require({start: len(data) for start, data in pads.items()} == dict(board.pads), "Eight stock padding files")
    return physical, nested, pads


def comparable_tree(rows, layout, payloads):
    result = []
    pending = []
    seen = []
    known = {str(payload.guid).upper(): payload for payload in payloads}
    for kind, subtype, address, size, crc, label in rows:
        if pending:
            require(kind == "Section" and subtype == pending.pop(0), "A76 injected section tree")
            continue
        if kind == "File":
            payload = next((payload for guid, payload in known.items() if guid in label.upper()), None)
            if payload is not None:
                seen.append(payload.name)
                pending = (["DXE dependency"] if payload.depex else []) + ["PE32 image", "UI"]
                continue
        if address in (f"{layout.main_start:08X}", f"{layout.main_start+24:08X}"):
            address = f"{int(address, 16)-layout.main_start+MAIN:08X}"
        if kind == "Image" or (kind, subtype) == ("Region", "BIOS") or \
                (kind == "Volume" and (address == f"{PARENT:08X}" or str(DELL_GUID).upper() in label.upper())) or \
                (kind == "Section" and subtype == "Volume image" and size == "0045E004"):
            crc = ""
        if address in (f"{DELL:08X}", f"{DELL+24:08X}"):
            size = crc = ""
        if kind == "Free space" and (address == f"{layout.parent_free_start:08X}" or
                                    (address == "N/A" and int(size, 16) == layout.dell_free)):
            address = size = crc = ""
        result.append((kind, subtype, address, size, crc, label))
    require(not pending, "A76 injected section truncation")
    return result, seen


def audit_parser(board, baseline, candidate, layout, payloads, folder):
    before, old_rows = parse_a76(baseline, folder / "base")
    after, new_rows = parse_a76(candidate, folder / "candidate")
    require(before == after, "New or changed UEFIExtract diagnostics")
    require(sum(b"| Microcode |" in line for line in after[0].splitlines()) == 5
            and b"Startup ACM" in after[0], "A76 early microcode and ACM inventory")
    stock = base_aligned(baseline)
    old = Layout(decode_container(stock, DELL, DELL_FFS, 16, 0x45E000)[1], layout.main, MAIN,
                 board.parent_free_start, DELL_FREE)
    a, none = comparable_tree(old_rows, old, payloads)
    b, added = comparable_tree(new_rows, layout, payloads)
    require(not none and added == [payload.name for payload in payloads] and a == b,
            "Unexpected UEFIExtract tree change")
    v0, n0, pads0 = fv_inventory(board, baseline, old_rows, old)
    v1, n1, pads1 = fv_inventory(board, candidate, new_rows, layout)
    require((v0, n0, pads0) == (v1, n1, pads1), "FV inventory or stock padding changed")
    return len(v1)+len(n1)


def diff_ranges(baseline, candidate):
    shift = FULL-len(baseline)
    first, last = DELL-shift, END-shift
    pos = DELL
    for changed, values in groupby(a != b for a, b in zip(baseline[first:last], candidate[first:last])):
        count = sum(1 for _ in values)
        if changed:
            yield pos, pos+count
        pos += count


def audit_outputs(board, stock, payloads, folder, scratch, emit_diff=True):
    version = subprocess.run([EXTRACT], capture_output=True)
    require(b"NE alpha 76" in version.stdout + version.stderr, "Expected UEFIExtract NE A76")
    bios_path, full_path = image_paths(board, folder)
    bios = bios_path.read_bytes()
    require(len(bios) == BASE, "BIOS output length")
    scratch.mkdir()
    if len(stock) == FULL:
        full = full_path.read_bytes()
        require(len(full) == FULL and full[BASE:] == bios, "Exact 8 MiB slice equality")
        candidate = full
    else:
        require(not full_path.exists(), "BIOS-only input has an unexpected full image")
        candidate = bios
    extract = scratch / "extracted"
    extract.mkdir()
    layout = audit_binary(board, stock, candidate, payloads, extract)
    volumes = []
    if len(stock) == FULL:
        volumes.append(audit_parser(board, stock, candidate, layout, payloads, scratch / "spi16"))
    volumes.append(audit_parser(board, stock[-BASE:], bios, layout, payloads, scratch / "bios8"))
    runs = list(diff_ranges(stock, candidate))
    exact_rows = [[f"0x{lo:06X}", f"0x{hi:06X}", f"0x{lo-BASE:06X}",
                   f"0x{hi-BASE:06X}", str(hi-lo)] for lo, hi in runs]
    if emit_diff:
        with (folder / "Diff-Ranges.csv").open("w", encoding="ascii", newline="") as stream:
            rows = csv.writer(stream, lineterminator="\n")
            rows.writerow(("SPI start", "SPI end exclusive", "BIOS start", "BIOS end exclusive", "Bytes"))
            rows.writerows(exact_rows)
    else:
        with (folder / "Diff-Ranges.csv").open(encoding="ascii", newline="") as stream:
            rows = csv.reader(stream)
            next(rows)
            require(list(rows) == exact_rows, "Exact diff range report")
    print(f"PASS {board.name}: FVs {','.join(map(str, volumes))} (16M,8M when paired), "
          "8/8 pads, 5/5 early microcodes, 0 new diagnostics")
    print(f"  Main +0x{layout.main_start-MAIN:X}; Dell free {layout.dell_free:,} B; "
          f"parent free {END-layout.parent_free_start:,} B")
    print(f"  SPI changes [{runs[0][0]:#08x}, {runs[-1][1]:#08x}), "
          f"{sum(hi-lo for lo, hi in runs):,} bytes in {len(runs):,} exact runs")
    return layout


def main():
    args = parser(__doc__).parse_args()
    board = BOARDS[args.board]
    stock = source(board, args.base_spi, args.base_bios8m)
    folder = output_directory(board, args, stock)
    WORK.mkdir(exist_ok=True)
    require(WORK.resolve() == WORK, "Work directory must stay inside the package")
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        audit_outputs(board, stock, production(board), folder, Path(tmp) / "audit", emit_diff=False)
    bios, full = image_paths(board, folder)
    paths = [bios] + ([full] if len(stock) == FULL else []) + [folder / "Diff-Ranges.csv"]
    expected = "".join(f"{digest(path.read_bytes())}  {path.name}\n" for path in paths)
    require((folder / "SHA256SUMS.txt").read_bytes() == expected.encode("ascii"), "Local output manifest")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, lzma.LZMAError) as exc:
        sys.exit(str(exc))
