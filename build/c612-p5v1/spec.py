"""Pinned C612 Stage 5A inputs and board-specific stock layout."""
import argparse
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
import struct
from uuid import UUID

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
WORK = HERE / "work"
OUT = HERE / "out"
EDK = ROOT / "toolchain/edk2"
TOOLS = EDK / "BaseTools/Bin/Win32"
EXTRACT = ROOT / "uefitool/UEFIExtract_NE_A76_win64/UEFIExtract.exe"

BASE, SPLIT, FULL = 0x800000, 0x8B0000, 0x1000000
PARENT, DELL, MAIN, END = 0x950000, 0x9790A0, 0xA445F0, 0xDAE000
DELL_TAIL, DELL_FREE = 0x2ACA68, 1775000
PARENT_GUID = UUID("4F1C52D3-D824-4D2A-A2F0-EC40C23C5916")
DELL_GUID = UUID("BDB6C5ED-6BF3-4909-837C-353F6DCBB6A2")
MAIN_GUID = UUID("5C60F367-A505-419A-859E-2A4FF6CA6FE5")
DELL_FFS = UUID("D099460A-8CC9-4B05-A5C3-24BCF51BBBCA")
MAIN_FFS = UUID("9E21FD93-9C72-4C15-8C4B-E77F1DB2D792")
LZMA_GUID = UUID("EE4E5898-3914-4259-9D6E-DC7BD79403CF")
MODINIT_DEPEX = bytes.fromhex(
    "02 e268561e8184d411bcf10080c73c8881 "
    "02 18f841646263444eb5707dba31dd2453 "
    "02 05a6dd3f6ea7464fad2912f4531b3d08 "
    "02 b1ccba26426fd411bce70080c73c8881 "
    "02 f63f580336cb4049947eb9b39f4afaf7 0303030308"
)
NAMES = ("C612Gui", "C612ModInitDxe", "C612NvmExpressDxe")
GUID_SUFFIXES = ("D303-C612-4A34-8B2E-202612190003", "D4E0-C612-4A34-B401-202612190001",
                 "D505-C612-4A34-A501-202612200001")
REGION_MAP = bytes.fromhex("00000000 0008ff0f 1500ff07 11001400 01001000")


@dataclass(frozen=True)
class Board:
    name: str
    spi: str
    tail_hash: str
    parent_free_start: int
    pads: tuple[tuple[int, int], ...]
    host: int
    hashes: tuple[str, str, str]

    @property
    def model(self):
        return self.name[1:]

    @property
    def stem(self):
        return f"T{self.model}-A34-C612-Stage5A-NoTBU"

    @property
    def policy(self):
        return UUID(self.model + "D505-C612-4A34-A501-202612200002")


BOARDS = {
    "t7810": Board(
        "t7810", "Dell/7810stockrom.bin",
        "f6938a167cceadaff766480f58f616fdb53159179e6b5557fb213b61a112d828",
        0xC61D50,
        ((0x8A3D08, 0xC2E0), (0xDBE048, 0xFA0), (0xF10B38, 0x30), (0xF116C8, 0x20),
         (0xF12888, 0x60), (0xF12F60, 0x88), (0xF137E0, 0x88), (0xF22148, 0xDBD70)),
        0x1A1B0000,
        ("64ca527b8f91f091c3f8243c9d2576395186d80928c9952f6d0c6a518bd061f1",
         "057cd98a3b6b9b40c38f1049c62f710effc7ce043630c37536c64a3ffb02fda4",
         "ed45887935eeb7de7380f98bf2aba161e55b14c268bf7fdf9493be361e82ef9d")),
    "t5810": Board(
        "t5810", "Dell/freshbios.bin",
        "8317d3efeac3440eb7b08d68c69b756709e528d90fa0082eb0d3f90577e21e66",
        0xC61D08,
        ((0x8A3B68, 0xC480), (0xDBE048, 0xFA0), (0xF10B58, 0x90), (0xF11748, 0x20),
         (0xF12908, 0x60), (0xF12FE0, 0x88), (0xF13860, 0x88), (0xF221C8, 0xDBCF0)),
        0xFFFF0000,
        ("1dccfb9502161d2a813b593db7563912d909a30e35e5c35d78da962cdd1a70a7",
         "496080b42f08f20c17764cc72e59778a93b2503647f979a078b03bd225748628",
         "81fcdcded2a988bd87f73b418e51e3fffdde303386330aae95ad26bf6bb88c89")),
}


@dataclass(frozen=True)
class Payload:
    name: str
    guid: UUID
    kind: int
    pe: bytes
    depex: bytes


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return sha256(data).hexdigest()


def descriptor_host(image):
    require(len(image) == FULL and image[16:20] == bytes.fromhex("5aa5f00f"), "16 MiB IFD signature")
    region = image[0x16] * 16
    master = image[0x18] * 16
    require(0x20 <= region <= 0xFEC and image[region:region + len(REGION_MAP)] == REGION_MAP
            and 0x20 <= master <= 0xFFC, "A34 descriptor region map")
    return struct.unpack_from("<I", image, master)[0]


def check_stock(board, data):
    require(len(data) in (BASE, FULL), "Expected exactly 8 MiB BIOS or 16 MiB SPI")
    if len(data) == FULL:
        descriptor_host(data)
    require(digest(data[len(data) - FULL + SPLIT:]) == board.tail_hash,
            "Stock A34 executable area does not match selected board")


def source(board, base_spi=None, base_bios8m=None):
    bios = base_bios8m.read_bytes() if base_bios8m else None
    if bios is not None:
        require(len(bios) == BASE, "--base-bios8m must be exactly 8 MiB")
        check_stock(board, bios)
        if base_spi is None:
            return bios
    full = (base_spi or ROOT / board.spi).read_bytes()
    check_stock(board, full)
    require(len(full) == FULL, "--base-spi must be exactly 16 MiB")
    if base_spi is None:
        require(descriptor_host(full) == board.host, "Baseline descriptor host mask")
    if bios is not None:
        require(full[BASE:] == bios, "BIOS capture must exactly match the supplied full capture")
    return full


def production(board):
    result = []
    build = EDK / f"Build/C612Dxe/{board.model}/RELEASE_VS2022/X64"
    compiled = (None, build / f"DxePkg/C612ModInitDxe{board.model}/OUTPUT/C612ModInitDxe.depex",
                build / f"NvmeUpstream/{board.model}/NvmExpressDxe/OUTPUT/C612NvmExpressDxe.depex")
    deps = (b"", MODINIT_DEPEX, b"" + board.policy.bytes_le + b"")
    guids = tuple(UUID(board.model + suffix) for suffix in GUID_SUFFIXES)
    for index, (name, expected, depex) in enumerate(zip(NAMES, board.hashes, deps)):
        package = "c612-p3v1" if index == 0 else "c612-p4v1"
        pe = (ROOT / "build" / package / "bin" / board.name / (name + ".efi")).read_bytes()
        require(digest(pe) == expected and pe[:2] == b"MZ", name + " write-locked production PE pin")
        if compiled[index]:
            require(compiled[index].read_bytes() == depex, name + " compiled DEPEX pin")
        result.append(Payload(name, guids[index], 0x09 if index == 0 else 0x07, pe, depex))
    return tuple(result)


def parser(description):
    options = argparse.ArgumentParser(description=description)
    options.add_argument("--board", required=True, choices=BOARDS)
    options.add_argument("--base-spi", type=Path, help="Optional stock 16 MiB SPI capture")
    options.add_argument("--base-bios8m", type=Path, help="Optional stock 8 MiB BIOS capture")
    return options


def output_directory(board, args, stock):
    mode = "bios-capture" if args.base_bios8m and not args.base_spi else (
        "spi-capture" if args.base_spi else "baseline")
    result = OUT / board.name / mode
    if mode != "baseline":
        result /= digest(stock)[:16]
    require(result.resolve().is_relative_to(OUT.resolve()) and OUT.resolve().is_relative_to(HERE),
            "Output must stay within the private package directory")
    for path in (args.base_spi or ROOT / board.spi, args.base_bios8m):
        if path:
            require(not path.resolve().is_relative_to(OUT.resolve()), "Input inside output directory")
    return result
