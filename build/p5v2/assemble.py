"""Build an offline candidate, verify independently, then publish to ignored out/."""
import sys
sys.dont_write_bytecode = True
import lzma
import subprocess
import tempfile
from spec import (DELL, MAIN, FREE, END, HERE, WORK, OUT, TOOLS, DRIVER, GUI,
                  GUID, DEPEX, PE, intake, require, digest)


def tool(name, *args):
    subprocess.run([TOOLS / (name + ".exe"), *args], check=True, cwd=WORK)


def make_ffs(name):
    sections = []

    def section(kind, *args):
        dest = WORK / (name + "." + kind)
        tool("GenSec", "-s", "EFI_SECTION_" + kind, "-o", dest, *args)
        sections.extend(["-i", dest])

    if name == DRIVER:
        source = WORK / "depex.bin"
        source.write_bytes(DEPEX)
        section("DXE_DEPEX", source)
    section("PE32", PE[name])
    section("USER_INTERFACE", "-n", name)
    dest = WORK / (name + ".ffs")
    kind = "DRIVER" if name == DRIVER else "APPLICATION"
    tool("GenFfs", "-t", "EFI_FV_FILETYPE_" + kind, "-g", GUID[name],
         "-o", dest, *sections)
    ffs = bytearray(dest.read_bytes())
    require(ffs[23] == 7, "Unexpected GenFfs state")
    ffs[23] ^= 255  # positive erase polarity in the Dell FV
    dest.write_bytes(ffs)
    return ffs


def assemble(stock):
    src, decoded = WORK / "dell.lzma", WORK / "dell.sections"
    src.write_bytes(stock[DELL+48:DELL+0xCB549])
    tool("LzmaCompress", "-d", "-o", decoded, src)
    buf = bytearray(decoded.read_bytes())
    # Require identical LZMA properties, dictionary, length and decoded data.
    encoded = WORK / "new.lzma"
    tool("LzmaCompress", "-e", "-o", encoded, decoded)
    require(encoded.read_bytes()[:13] == src.read_bytes()[:13] and
            lzma.decompress(encoded.read_bytes()) == buf, "OEM LZMA round trip")
    pos = 16 + 0x2ACA68
    require(len(buf) == 0x45E010 and buf[pos:] == b"\xff"*1775000, "Dell free space")
    for name in (DRIVER, GUI):
        ffs = make_ffs(name)
        require(pos + len(ffs) <= len(buf), "Dell overflow")
        buf[pos:pos+len(ffs)] = ffs
        pos = (pos + len(ffs) + 7) & ~7
    decoded.write_bytes(buf)
    tool("LzmaCompress", "-e", "-o", encoded, decoded)
    container = bytearray(stock[DELL:DELL+48]) + encoded.read_bytes()
    container[20:23] = len(container).to_bytes(3, "little")
    container[24:27] = (len(container)-24).to_bytes(3, "little")
    container[16] = 0
    container[16] = (-sum(container[:17])-sum(container[18:23])) & 255
    container.extend(b"\xff" * (-len(container) % 8))
    span = container + stock[MAIN:FREE]
    require(len(span) <= END-DELL, "Physical parent overflow")
    return stock[:DELL] + span.ljust(END-DELL, b"\xff") + stock[END:]


if __name__ == "__main__":
    candidate = assemble(intake())
    OUT.parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=WORK) as folder:
        from pathlib import Path
        path = Path(folder) / "candidate.bin"
        path.write_bytes(candidate)
        subprocess.run([sys.executable, "-B", HERE / "verify.py", "--candidate", path], check=True)
        path.replace(OUT)
    print(OUT.name, digest(candidate))
