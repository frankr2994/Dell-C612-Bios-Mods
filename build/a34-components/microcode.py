"""Standalone offline A34 early-store experiments. No device or private SPI access."""
from hashlib import sha256
from pathlib import Path
import struct

HERE = Path(__file__).resolve().parent
FACTORY = "4e02357c886f2b9d7541d071f99af2eef4ef096d96fe146dec280f884089a814"
DONOR = "4793c4cfab3a757895f38cb20affbe5a6cf77f12ed00a8297fb7b0fbbd4e085b"
FIT, START, END = 0x5AE100, 0x150090, 0x179090
EXPECTED = {
    0x306F2: (0x6F, 0x49, "78021d5f3de826d80061317bcba9fbaa17c813626fcf3cb4b19a2f1cfa2dad52"),
    0x406F1: (0xEF, 0x0B000041, "de25970828153cc74dc7e1f1f3752fa9abbe1ebd75cd932625f4deefb60d2134"),
}


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def digest(data):
    return sha256(data).hexdigest()


def read_entries(data, count):
    base = (1 << 32) - len(data)
    fit = struct.unpack_from("<Q", data, len(data) - 64)[0] - base
    require(fit == (FIT if count == 5 else 0xBF0000), "FIT pointer")
    table = data[fit:fit + 416]
    require(table[:11] == b"_FIT_   \x1a\0\0", "FIT header")
    require(not table[14] & 128 or sum(table) % 256 == 0, "FIT checksum")
    records = {}
    for i in range(1, 26):
        entry = table[16*i:16*i+16]
        if entry[14] & 127 != 1:
            continue
        start = int.from_bytes(entry[:8], "little") - base
        require(0 <= start <= len(data)-48 and start % 16 == 0, "offset")
        version, rev, _, cpuid, _, loader, mask, size, total = struct.unpack_from("<9I", data, start)
        require(version == loader == 1 and total == size + 48 and total % 1024 == 0, "header")
        block = data[start:start+total]
        require(len(block) == total and sum(struct.unpack(f"<{total//4}I", block)) % 2**32 == 0, "patch checksum")
        require(cpuid not in records and i == len(records)+1, "FIT order")
        records[cpuid] = (start, mask, rev, block)
    require(len(records) == count, "microcode count")
    return records


def source():
    root = next(p for p in HERE.parents if (p / "BiosFiles").is_dir() and
                (p / "build/phase0-A34-v01/T5810-A34-System-BIOS.bin").is_file())
    stock = (root / "build/phase0-A34-v01/T5810-A34-System-BIOS.bin").read_bytes()
    donor = (root / "BiosFiles/X99UD4P_Complete (1)/X99UD4PMod.F23f").read_bytes()
    require(digest(stock) == FACTORY and digest(donor) == DONOR, "source mismatch")
    return stock, donor


def build(stock, donor, selected):
    require(digest(stock) == FACTORY and digest(donor) == DONOR, "source mismatch")
    require(selected and set(selected) <= EXPECTED.keys(), "unknown target")
    early = read_entries(stock, 5)
    other = read_entries(donor, 4)
    require(stock[END:END+4] == b"MPDT" and stock[END-8192:END] == b"\xff"*8192, "MPDT")
    image = bytearray(stock)
    offset = START
    for i, (cpu, (_, mask, rev, patch)) in enumerate(early.items(), 1):
        if cpu in selected:
            _, newmask, newrev, patch = other[cpu]
            require((newmask, newrev, digest(patch)) == EXPECTED[cpu] and
                    newmask == mask and newrev > rev, "identity")
        require(offset+len(patch) <= END, "microcode exceeds MPDT boundary")
        struct.pack_into("<Q", image, FIT+16*i, 0xff800000+offset)
        image[offset:offset+len(patch)] = patch
        offset += len(patch)
    image[FIT+14:FIT+16] = b"\x80\0"
    image[FIT+15] = -sum(image[FIT:FIT+416]) & 255
    verify(stock, image, selected)
    return bytes(image)


def verify(stock, image, selected):
    require(digest(stock) == FACTORY and len(image) == len(stock), "factory")
    require(set(selected) <= EXPECTED.keys() and selected, "selection")
    require(image[:START] == stock[:START] and image[END:FIT+14] == stock[END:FIT+14] and
            image[FIT+96:] == stock[FIT+96:], "outside patch area")
    require(image[FIT+14] == 128 and sum(image[FIT:FIT+416]) % 256 == 0, "FIT checksum")
    orig = read_entries(stock, 5)
    updated = read_entries(image, 5)
    require(list(orig) == list(updated), "CPU order")
    pos = START
    for i, (cpu, (at, mask, rev, block)) in enumerate(updated.items(), 1):
        footer = FIT+16*i+8
        require(image[footer:footer+8] == stock[footer:footer+8], "FIT metadata")
        require(at == pos and mask == orig[cpu][1], "layout")
        if cpu in selected:
            require((mask, rev, digest(block)) == EXPECTED[cpu], "revision")
        else:
            require(block == orig[cpu][3], "unrelated patch")
        pos += len(block)
    require(pos <= END and image[pos:END] == b"\xff"*(END-pos), "padding")
    return END-pos


if __name__ == "__main__":
    stock, donor = source()
    out = HERE / "out"
    out.mkdir(exist_ok=True)
    for cpu in EXPECTED:
        candidate = build(stock, donor, {cpu})
        path = out / f"A34-{cpu:05X}-only-OFFLINE.region"
        path.write_bytes(candidate)
        remaining = verify(stock, path.read_bytes(), {cpu})
        print(path.name, remaining, "bytes free", digest(candidate))
