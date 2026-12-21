"""Assemble and independently audit a private, write-locked C612 A34 image."""
import lzma
from pathlib import Path
import subprocess
import sys
import tempfile

from spec import (BASE, BOARDS, DELL, DELL_FREE, DELL_TAIL, END, FULL, MAIN, TOOLS, WORK,
                  digest, output_directory, parser, production, require, source)


def tool(name, *args):
    result = subprocess.run([TOOLS / (name + ".exe"), *args], capture_output=True)
    require(result.returncode == 0, f"{name} failed (exit {result.returncode})")


def make_ffs(payload, folder):
    sections = []
    for kind, data in (("DXE_DEPEX", payload.depex), ("PE32", payload.pe),
                       ("USER_INTERFACE", None)):
        if data == b"":
            continue
        dest = folder / (payload.name + "." + kind)
        if data is None:
            args = ("-n", payload.name)
        else:
            body = dest.with_suffix("." + kind + ".bin")
            body.write_bytes(data)
            args = (body,)
        tool("GenSec", "-s", "EFI_SECTION_" + kind, "-o", dest, *args)
        sections.extend(("-i", dest))

    dest = folder / (payload.name + ".ffs")
    file_type = "APPLICATION" if payload.kind == 9 else "DRIVER"
    tool("GenFfs", "-t", "EFI_FV_FILETYPE_" + file_type, "-g", str(payload.guid),
         "-o", dest, *sections)
    result = bytearray(dest.read_bytes())
    require(result[23] == 7, "Unexpected GenFfs state")
    result[23] ^= 0xFF
    return result


def unpack_dell(stock, folder):
    dell = DELL + len(stock) - FULL
    length = int.from_bytes(stock[dell+20:dell+23], "little")
    compressed = stock[dell+48:dell+length]
    source_path = folder / "stock.lzma"
    decoded = folder / "stock.sections"
    source_path.write_bytes(compressed)
    tool("LzmaCompress", "-d", "-o", decoded, source_path)
    result = decoded.read_bytes()
    require(len(result) == 0x45E010 and result == lzma.decompress(compressed, format=lzma.FORMAT_ALONE),
            "Stock Dell LZMA container")
    return result


def repack(board, stock, sections, folder):
    """Replace the compressed Dell container and carry the aligned Main file verbatim."""
    shift = len(stock) - FULL
    dell, main, free, end = (value + shift for value in (DELL, MAIN, board.parent_free_start, END))
    require(stock[free:end] == b"\xff" * (end - free), "Stock physical parent tail")
    length = int.from_bytes(stock[dell+20:dell+23], "little")
    require(dell + ((length+7) & ~7) == main, "Stock Dell container bounds")
    src, dest = folder / "dell.sections", folder / "new.lzma"
    src.write_bytes(sections)
    tool("LzmaCompress", "-e", "-o", dest, src)
    encoded = dest.read_bytes()
    require(encoded[:13] == stock[dell+48:dell+61] and
            lzma.decompress(encoded, format=lzma.FORMAT_ALONE) == sections, "LZMA properties/round trip")
    container = bytearray(stock[dell:dell+48]) + encoded
    container[20:23] = len(container).to_bytes(3, "little")
    container[24:27] = (len(container)-24).to_bytes(3, "little")
    container[16] = 0
    container[16] = (-sum(container[:17]) - sum(container[18:23])) & 0xFF
    container.extend(b"\xff" * (-len(container) % 8))
    replacement = container + stock[main:free]
    require(len(replacement) <= end-dell, "Physical parent overflow")
    return stock[:dell] + replacement.ljust(end-dell, b"\xff") + stock[end:]


def assemble(board, stock, payloads, folder):
    sections = bytearray(unpack_dell(stock, folder))
    start = 16 + DELL_TAIL
    require(sections[start:] == b"\xff" * DELL_FREE, "Stock decompressed Dell tail")
    for payload in payloads:
        file = make_ffs(payload, folder)
        end = start + len(file)
        require(((end + 7) & ~7) <= len(sections), "Dell FV overflow")
        sections[start:end] = file
        start = (end + 7) & ~7
    return repack(board, stock, sections, folder)


def publish(files, output, folder):
    # Publish the BIOS, SPI, diff and manifest as one directory rename.
    ready = folder / "verified"
    ready.mkdir()
    for path in files:
        path.rename(ready / path.name)
    output.parent.mkdir(parents=True, exist_ok=True)
    try:
        ready.rename(output)
    except FileExistsError:
        require(output.is_dir() and {p.name for p in output.iterdir()} == {p.name for p in ready.iterdir()}
                and all((output / path.name).read_bytes() == path.read_bytes() for path in ready.iterdir()),
                "Existing output differs from the verified image set")


def main():
    from verify import audit_outputs, image_paths

    args = parser(__doc__).parse_args()
    board = BOARDS[args.board]
    stock = source(board, args.base_spi, args.base_bios8m)
    output = output_directory(board, args, stock)
    payloads = production(board)
    WORK.mkdir(exist_ok=True)
    require(WORK.resolve() == WORK, "Work directory must stay inside the package")
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        folder = Path(tmp)
        builders = (folder / "first", folder / "repeat")
        for builder in builders:
            builder.mkdir()
        rebuilt, repeat = [assemble(board, stock, payloads, builder) for builder in builders]
        require(rebuilt == repeat, "Repeat assembly changed bytes")
        bios, full = image_paths(board, folder)
        bios.write_bytes(rebuilt[-BASE:])
        files = [bios]
        if len(stock) == FULL:
            full.write_bytes(rebuilt)
            files.append(full)
        audit_outputs(board, stock, payloads, folder, folder / "audit")
        files.append(folder / "Diff-Ranges.csv")
        manifest = folder / "SHA256SUMS.txt"
        manifest.write_text("".join(f"{digest(path.read_bytes())}  {path.name}\n" for path in files),
                            encoding="ascii", newline="\n")
        files.append(manifest)
        publish(files, output, folder)
        print(f"{board.name}: deterministic assembly verified in {output.relative_to(WORK.parent)}")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, lzma.LZMAError) as exc:
        sys.exit(str(exc))
