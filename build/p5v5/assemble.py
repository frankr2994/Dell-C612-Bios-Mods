"""Build an offline candidate, verify independently, then publish to ignored out/."""
import sys
sys.dont_write_bytecode = True
import lzma
import subprocess
import tempfile
import argparse
from pathlib import Path
from spec import (DELL, MAIN, FREE, END, HERE, WORK, OUT, TOOLS, DRIVER, GUI,
                  PATCH, PATCH_HASH, GUID, DEPEX, PE, BASE, PRIVATE, REGIONS, merge, private_input, intake, require, digest)


def tool(name, *args):
    subprocess.run([TOOLS / (name + ".exe"), *args], check=True, cwd=WORK)


def make_ffs(name, stage):
    sections = []

    def section(kind, *args):
        dest = WORK / (name + "." + kind)
        tool("GenSec", "-s", "EFI_SECTION_" + kind, "-o", dest, *args)
        sections.extend(["-i", dest])

    if name == DRIVER:
        source = WORK / "depex.bin"
        source.write_bytes(DEPEX)
        section("DXE_DEPEX", source)
    if name == PATCH:
        section("RAW", WORK / "update.bin")
    else:
        section("PE32", PE[stage][name])
        section("USER_INTERFACE", "-n", name)
    dest = WORK / (name + ".ffs")
    kind = {DRIVER: "DRIVER", GUI: "APPLICATION", PATCH: "FREEFORM"}[name]
    tool("GenFfs", "-t", "EFI_FV_FILETYPE_" + kind, "-g", GUID[name],
         "-o", dest, *sections)
    ffs = bytearray(dest.read_bytes())
    require(ffs[23] == 7, "Unexpected GenFfs state")
    ffs[23] ^= 255  # positive erase polarity in the Dell FV
    dest.write_bytes(ffs)
    return ffs


def assemble(stage):
    stock = intake(stage)
    WORK.mkdir(exist_ok=True)
    dell, main, free, end = (x - BASE for x in (DELL, MAIN, FREE, END))
    src, decoded = WORK / "dell.lzma", WORK / "dell.sections"
    src.write_bytes(stock[dell+48:dell+0xCB549])
    tool("LzmaCompress", "-d", "-o", decoded, src)
    buf = bytearray(decoded.read_bytes())
    # Require identical LZMA properties, dictionary, length and decoded data.
    encoded = WORK / "new.lzma"
    tool("LzmaCompress", "-e", "-o", encoded, decoded)
    require(encoded.read_bytes()[:13] == src.read_bytes()[:13] and
            lzma.decompress(encoded.read_bytes()) == buf, "OEM LZMA round trip")
    pos = 16 + 0x2ACA68
    require(len(buf) == 0x45E010 and buf[pos:] == b"\xff"*1775000, "Dell free space")
    patch = stock[0x150090:0x158890]
    require(digest(patch) == PATCH_HASH, "Factory 306F2")
    (WORK / "update.bin").write_bytes(patch)
    for name in (DRIVER, GUI, PATCH):
        ffs = make_ffs(name, stage)
        require(pos + len(ffs) <= len(buf), "Dell overflow")
        buf[pos:pos+len(ffs)] = ffs
        pos = (pos + len(ffs) + 7) & ~7
    decoded.write_bytes(buf)
    tool("LzmaCompress", "-e", "-o", encoded, decoded)
    container = bytearray(stock[dell:dell+48]) + encoded.read_bytes()
    container[20:23] = len(container).to_bytes(3, "little")
    container[24:27] = (len(container)-24).to_bytes(3, "little")
    container[16] = 0
    container[16] = (-sum(container[:17])-sum(container[18:23])) & 255
    container.extend(b"\xff" * (-len(container) % 8))
    span = container + stock[main:free]
    require(len(span) <= end-dell, "Physical parent overflow")
    image = bytearray(stock[:dell] + span.ljust(end-dell, b"\xff") + stock[end:])
    # SEC and CpuMpDxe both walk contiguous v1 headers. Preserve the MPDT.
    image[0x150090:0x177090] = stock[0x158890:0x177090] + b"\xff"*len(patch)
    fit = 0x5ae100
    for i in range(1, 5):
        slot = fit + i*16
        address = int.from_bytes(stock[slot+16:slot+24], "little")
        image[slot:slot+8] = (address-len(patch)).to_bytes(8, "little")
    image[fit+80:fit+96] = b"\xff"*16
    image[fit+14] = 0x80
    image[fit+15] = 0
    image[fit+15] = -sum(image[fit:fit+416]) & 255
    return bytes(image)


def main():
    parser = argparse.ArgumentParser(description="Offline T5810 A34 builder and private owner merge")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--merge-dump", type=Path, help="Stock owner SPI backup")
    mode.add_argument("--regions-only", action="store_true", help="Never open a private SPI file")
    parser.add_argument("--stage", choices=REGIONS)
    parser.add_argument("--region", type=Path, help="Downloaded BIOS region for merge")
    args = parser.parse_args()
    OUT.mkdir(exist_ok=True)
    if args.merge_dump:
        if not args.stage:
            parser.error("Select --stage 5c")
        region = (args.region or REGIONS[args.stage]).read_bytes()
        data = merge(args.merge_dump.read_bytes(), region, args.stage)
        # Never overwrite an owner's backup or publish a merged file as a region.
        path = OUT / ("private-owner-" + args.stage + "-16M.bin")
        with path.open("xb") as stream:
            stream.write(data)
        require(path.read_bytes() == data, "Merge readback")
        print(path.name, digest(data))
        return
    if args.region or args.stage:
        parser.error("--region and --stage require --merge-dump")
    WORK.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=WORK) as folder:
        files = []
        for stage, dest in REGIONS.items():
            data = assemble(stage)
            require(data == assemble(stage), "Repeat build mismatch")
            path = Path(folder) / dest.name
            path.write_bytes(data)
            files.append((path, dest))
        if not args.regions_only:
            path = Path(folder) / PRIVATE.name
            path.write_bytes(merge(private_input(), files[0][0].read_bytes(), "5c"))
            files.append((path, PRIVATE))
        cmd = [sys.executable, "-B", HERE / "verify.py", "--candidate", folder]
        subprocess.run(cmd + (["--regions-only"] if args.regions_only else []), check=True)
        for path, dest in files:
            path.replace(dest)
            print(dest.name, digest(dest.read_bytes()))


if __name__ == "__main__":
    main()
