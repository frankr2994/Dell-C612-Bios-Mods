"""Offline, stock-microcode T5810 region with the write-locked setup and DXE pair."""
import sys
import tempfile
from uuid import UUID

from microcode import HERE, FACTORY, digest, require

sys.path.insert(0, str(HERE.parent / "c612-p5v1"))
import assemble
import spec
import verify

BOARD = spec.BOARDS["t5810"]
GUI = "8a877f7e820609248e7bb02add64b01f222ece69aa830fe6b463efcd4189bab4"
INIT = "34878eb44ef5ac9399e96f268eb618bc30d798e749ec0c60981bc65a34cb1d73"
NVME = "81fcdcded2a988bd87f73b418e51e3fffdde303386330aae95ad26bf6bb88c89"


def inputs():
    root = next(p for p in HERE.parents if (p / "toolchain/edk2/BaseTools/Bin/Win32/GenSec.exe").is_file())
    edk = root / "toolchain/edk2"
    assemble.TOOLS = edk / "BaseTools/Bin/Win32"
    verify.EXTRACT = root / "uefitool/UEFIExtract_NE_A76_win64/UEFIExtract.exe"
    stock = (root / "build/phase0-A34-v01/T5810-A34-System-BIOS.bin").read_bytes()
    require(digest(stock) == FACTORY, "A34 factory image required")
    x64 = edk / "Build/T5810DxeP4V5/RELEASE_VS2022/X64"
    init = (x64 / "DxePkg/T5810ModInitDxe/OUTPUT/T5810ModInitDxe.depex").read_bytes()
    nvme = (x64 / "NvmeUpstream/NvmExpressDxe/OUTPUT/T5810NvmExpressDxe.depex").read_bytes()
    require(init == spec.MODINIT_DEPEX and nvme == b"\x02" + BOARD.policy.bytes_le + b"\x08", "DEPEX")
    files = [
        ("T5810Gui", "5810D303-C612-4A34-8B2E-202612190003", HERE.parent / "p3v5", GUI, b""),
        ("T5810ModInitDxe", "5810D4E0-C612-4A34-B401-202612190001", root / "build/p4v5", INIT, init),
        ("T5810NvmExpressDxe", "5810D505-C612-4A34-A501-202612200001", root / "build/p4v5", NVME, nvme),
    ]
    payloads = []
    for name, guid, folder, sha, dep in files:
        data = (folder / (name + ".efi")).read_bytes()
        require(digest(data) == sha, "Expected write-locked production build " + name)
        payloads.append(spec.Payload(name, UUID(guid), 7 if dep else 9, data, dep))
    require(payloads[0].guid.bytes_le in payloads[1].pe, "GUI linkage")
    require(all(BOARD.policy.bytes_le in item.pe for item in payloads[1:]), "NVMe linkage")
    return stock, payloads


def main():
    stock, payloads = inputs()
    out = HERE / "out"
    out.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        folder = HERE / tmp
        candidate = assemble.assemble(BOARD, stock, payloads, folder)
        layout = verify.audit_binary(BOARD, stock, candidate, payloads, folder)
        count = verify.audit_parser(BOARD, stock, candidate, layout, payloads, folder / "report")
        verify.nvme_binding_version(payloads[2].pe)  # Raises unless exactly one binding reports 0x10.
        print("Validated firmware volumes", count)
        for p in payloads:
            require((folder / (p.name + ".efi")).read_bytes() == p.pe, "re-extraction")
        destination = out / "A34-Setup35-StockCPU-WriteLocked-OFFLINE.region"
        destination.write_bytes(candidate)
        require(destination.read_bytes() == candidate, "output verification")
        print(destination.name, digest(candidate))


if __name__ == "__main__":
    main()
