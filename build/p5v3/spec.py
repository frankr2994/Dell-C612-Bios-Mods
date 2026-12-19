"""Pinned offline A34 NoTBU intake. No hardware access."""
from hashlib import sha256
from pathlib import Path
from uuid import UUID

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
WORK = HERE / "work"
OUT = HERE / "out"
PRIVATE = OUT / "T5810-A34-Mod-Stage5C-NoTBU-16M.bin"
REGIONS = {"5b": OUT / "T5810-A34-Mod-Stage5B-GuiReadOnly-8M-BiosRegion.bin",
           "5c": OUT / "T5810-A34-Mod-Stage5C-NoTBU-8M-BiosRegion.bin"}
BASE, SPLIT = 0x800000, 0x8B0000
CLEAN = ROOT / "build/phase0-A34-v01/T5810-A34-System-BIOS.bin"
CLEAN_HASH = "4e02357c886f2b9d7541d071f99af2eef4ef096d96fe146dec280f884089a814"
TAIL_HASH = "8317d3efeac3440eb7b08d68c69b756709e528d90fa0082eb0d3f90577e21e66"
RELEASE_HASH = {"5b": "a5aed45e5ee81d35228d042c134621a4c862e23d332dc66151de34587470c103", "5c": "a161a7309492b613b746c27eabc6e31d7dcf6d750e0f643b59a5940609d9ca01"}
PRIVATE_HASH = "cfbf29d47d9dbc165dbcca9e4352e660ba9e604fafa4be4ccd50c09256c95232"
TOOLS = ROOT / "toolchain/edk2/BaseTools/Bin/Win32"
EXTRACT = ROOT / "uefitool/UEFIExtract_NE_A76_win64/UEFIExtract.exe"
LEGACY = ROOT / "uefitool/UEFIReplace_0.28.0_win32/UEFIReplace.exe"
STOCK = ROOT / "Dell/freshbios.bin"
STOCK_HASH = "f2bb0ebf1419eb87e32f9c2b4a804ba25b721a74439c78d0ef4e349244ae8539"
DRIVER = "T5810ModInitDxe"
GUI = "T5810Gui"
GUID = {DRIVER: "5810D4E0-C612-4A34-B401-202612190001",
        GUI: "5810D303-C612-4A34-8B2E-202612190003"}
PE = {"5b": {DRIVER: ROOT / "build/p4v2/T5810ModInitDxe-Stage5B.efi",
      GUI: ROOT / "build/p3v1/T5810Gui.efi"},
      "5c": {DRIVER: ROOT / "build/p4v3/T5810ModInitDxe-NoTBU.efi",
             GUI: ROOT / "build/p3v2/T5810Gui-Active.efi"}}
HASH = {"5b": {DRIVER: "b05436198ec2e5b9bf06be79dc9cf9a80e9d36d81c4ff8295ce46744b6e675f3",
        GUI: "ac08079c953a51ef307f573b901fde4a7368e5557757103c8ccee1f0961950b5"},
        "5c": {DRIVER: "1eb00f6e3ee491cd6d5428013fa49002232eb4c255e9c5b727f285afecc821a1",
               GUI: "d9d4ae088b7728f5cf68256b2df4e37b79328d1f9a37c4c80faf88a4f636de2a"}}
DEPEX = bytes.fromhex("02 e268561e8184d411bcf10080c73c8881 02 18f841646263444eb5707dba31dd2453 03 08")
DELL, MAIN, FREE, END = 0x9790A0, 0xA445F0, 0xC61D08, 0xDAE000


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def digest(data):
    return sha256(data).hexdigest()


def intake(stage):
    # No SPI file or owner data is opened in the release build.
    raw = CLEAN.read_bytes()
    require(len(raw) == BASE and digest(raw) == CLEAN_HASH, "Factory A34 payload")
    for name, path in PE[stage].items():
        data = path.read_bytes()
        require(digest(data) == HASH[stage][name], name)
        require(b"RSDS" not in data and b"\\Users\\" not in data, "Local debug path")
        require((b"\x0f\x30" in data) == (name == DRIVER and stage == "5c"), "WRMSR census")
    driver = PE[stage][DRIVER].read_bytes()
    for guid in ("8A91B1E1-56C7-4ADC-ABEB-1C2CA1729EFF", GUID[GUI]):
        require(UUID(guid).bytes_le in driver, "Missing linkage " + guid)
    return raw


def private_input():
    data = STOCK.read_bytes()
    require(digest(data) == STOCK_HASH, "Private reference input")
    return data


def merge(owner, region, stage):
    require(len(owner) == 2*BASE and len(region) == BASE, "Image size")
    require(digest(region) == RELEASE_HASH[stage], "Unrecognized release")
    require(owner[16:20] == bytes.fromhex("5aa5f00f") and owner[22] == 4 and
            owner[64:84] == bytes.fromhex("00000000 0008ff0f 1500ff07 11001400 01001000"),
            "Incompatible descriptor or flash region map")
    require(digest(owner[SPLIT:]) == TAIL_HASH, "Expected stock T5810 A34 code region")
    result = owner[:SPLIT] + region[SPLIT-BASE:]
    require(result[:SPLIT] == owner[:SPLIT] and len(result) == len(owner), "Owner data changed")
    return result
