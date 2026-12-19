"""Pinned offline Stage 5B intake. No hardware access."""
from hashlib import sha256
from pathlib import Path
import re
from uuid import UUID

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
WORK = HERE / "work"
OUT = HERE / "out" / "T5810-A34-Mod-Stage5B-GuiReadOnly.bin"
TOOLS = ROOT / "toolchain/edk2/BaseTools/Bin/Win32"
EXTRACT = ROOT / "uefitool/UEFIExtract_NE_A76_win64/UEFIExtract.exe"
LEGACY = ROOT / "uefitool/UEFIReplace_0.28.0_win32/UEFIReplace.exe"
STOCK = ROOT / "Dell/freshbios.bin"
STOCK_HASH = "f2bb0ebf1419eb87e32f9c2b4a804ba25b721a74439c78d0ef4e349244ae8539"
DRIVER = "T5810ModInitDxe"
GUI = "T5810Gui"
GUID = {DRIVER: "5810D4E0-C612-4A34-B401-202612190001",
        GUI: "5810D303-C612-4A34-8B2E-202612190003"}
PE = {DRIVER: ROOT / "build/p4v2/T5810ModInitDxe-Stage5B.efi",
      GUI: ROOT / "build/p3v1/T5810Gui.efi"}
HASH = {DRIVER: "b05436198ec2e5b9bf06be79dc9cf9a80e9d36d81c4ff8295ce46744b6e675f3",
        GUI: "ac08079c953a51ef307f573b901fde4a7368e5557757103c8ccee1f0961950b5"}
DEPEX = bytes.fromhex("02 e268561e8184d411bcf10080c73c8881 02 18f841646263444eb5707dba31dd2453 03 08")
DELL, MAIN, FREE, END = 0x9790A0, 0xA445F0, 0xC61D08, 0xDAE000


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def digest(data):
    return sha256(data).hexdigest()


def intake():
    raw = STOCK.read_bytes()
    require(len(raw) == 1 << 24 and digest(raw) == STOCK_HASH, "Unexpected stock SPI")
    for name in PE:
        require(digest(PE[name].read_bytes()) == HASH[name], name)
        require(b"\x0f\x30" not in PE[name].read_bytes(), "WRMSR byte sequence in " + name)
    require(UUID("8A91B1E1-56C7-4ADC-ABEB-1C2CA1729EFF").bytes_le in PE[DRIVER].read_bytes(), "POST linkage")
    require(UUID(GUID[GUI]).bytes_le in PE[DRIVER].read_bytes(), "GUI linkage")
    for header, flags in [
        ("p2v1/ConfigLib/Include/T5810BuildFlags.h",
         ["ALLOW_REAL_NVRAM_WRITE", "OVMF_MOCK_BUILD", "TEST_PROFILE"]),
        ("p4v2/DxePkg/Include/T5810DxeInternal.h", ["ALLOW_REAL_HW_APPLY", "ALLOW_REAL_F2_HOOK"]),
    ]:
        text = (ROOT / "build" / header).read_text(encoding="utf8")
        for flag in flags:
            require(re.findall(r"^#define\s+T5810_" + flag + r"\s+(\S+)", text, re.M) == ["0"], flag)
    WORK.mkdir(exist_ok=True)
    return raw
