"""Measure PE images and estimate Dell FV occupancy without creating any FFS or ROM."""
from hashlib import sha256
import argparse
from pathlib import Path
import subprocess
import tempfile
from uuid import UUID
from struct import unpack_from
from prepare_nvme import board_guid

here = Path(__file__).resolve().parent
edk = here.parents[1] / "toolchain/edk2"
tool = edk / "BaseTools/Bin/Win32/LzmaCompress.exe"


def align(size, boundary):
    return (size + boundary - 1) & -boundary


def binding_version(data):
    # X64 EFI_DRIVER_BINDING_PROTOCOL has three code RVAs followed by UINT32 Version.
    pe, = unpack_from("<I", data, 0x3c)
    assert data[pe:pe+4] == b"PE\0\0"
    machine, count = unpack_from("<HH", data, pe+4)
    assert machine == 0x8664
    optional, = unpack_from("<H", data, pe+20)
    sections = {}
    for n in range(count):
        pos = pe + 24 + optional + n*40
        name, length, address, _, offset = unpack_from("<8sIIII", data, pos)
        sections[name.rstrip(b"\0")] = length, address, offset
    size, lo, _ = sections[b".text"]
    length, _, offset = sections[b".data"]
    versions = []
    for pos in range(offset, offset+length-47, 8):
        a, b, c, version = unpack_from("<QQQI", data, pos)
        if version and all(lo <= p < lo+size for p in (a, b, c)) and data[pos+28:pos+48] == bytes(20):
            versions.append(version)
    assert len(versions) == 1, versions
    return versions[0]


def check(board: str):
    if not __debug__:
        raise RuntimeError("Verification requires assertions")
    model = board[1:]
    local = here / "bin" / board
    x64 = edk / f"Build/C612Dxe/{model}/RELEASE_VS2022/X64"
    policy = UUID(board_guid(model, "NVME_POLICY_GUID")).bytes_le
    peer = UUID(board_guid("7810" if model == "5810" else "5810", "NVME_POLICY_GUID")).bytes_le
    candidate = UUID(board_guid(model, "NVME_FILE_GUID")).bytes_le
    gui = UUID(board_guid(model, "GUI_FILE_GUID")).bytes_le
    flight = UUID(board_guid(model, "BOOT_LOG_PROTOCOL_GUID")).bytes_le
    next_boot = UUID(board_guid(model, "NEXT_BOOT_GUID")).bytes_le
    fault = UUID(f"{model}D505-C612-4A34-A501-202612200003").bytes_le
    source = (here / f"NvmeUpstream/{model}/NvmExpress.c").read_text(encoding="utf-8")
    for entry in ("Supported", "Start"):
        start = source.index(f"\nNvmExpressDriverBinding{entry} (")
        assert source.index("if (!NvmePermitted ())", start) < source.index("gBS->OpenProtocol (", start)
    for template, guid_name in (
        (here.parent / f"c612-p3v2/GuiPkg/C612Gui{model}.inf", "GUI_FILE_GUID"),
        (here / f"DxePkg/C612ModInitDxe{model}.inf", "MOD_INIT_FILE_GUID"),
        (here / f"NvmeUpstream/{model}/NvmExpressDxe.inf", "NVME_FILE_GUID"),
    ):
        file_guid = next(line.split("=", 1)[1].strip() for line in template.read_text().splitlines()
                         if line.strip().startswith("FILE_GUID"))
        assert UUID(file_guid) == UUID(board_guid(model, guid_name))
    init = (x64 / f"DxePkg/C612ModInitDxe{model}/OUTPUT/C612ModInitDxe.depex").read_bytes()
    driver = (x64 / f"NvmeUpstream/{model}/NvmExpressDxe/OUTPUT/C612NvmExpressDxe.depex").read_bytes()
    assert driver == bytes([2]) + policy + bytes([8])
    assert len(init) == 90 and init.endswith(bytes([3, 3, 3, 3, 8])) and policy not in init
    total = compressed = used = 0
    print(f"{board} PE bytes / LZMA bytes / DEPEX bytes / estimated FFS bytes / SHA-256")
    for path, dep in [(here.parent / "c612-p3v2/bin" / board / "C612Gui.efi", b""),
                      (local / "C612ModInitDxe.efi", init),
                      (local / "C612NvmExpressDxe.efi", driver)]:
        data = path.read_bytes()
        assert data.startswith(b"MZ")
        if dep == driver:
            assert candidate in data and policy in data and fault not in data and peer not in data
            test = (local / "harness" / path.name).read_bytes()
            assert binding_version(data) == 0x10 and binding_version(test) == 0x11
            assert candidate in test and policy in test
        if dep == init:
            active = (local / "unlocked" / path.name).read_bytes()
            assert policy in data and peer not in data and flight in data
            assert gui not in data
            assert gui in active and next_boot in active and flight in active
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory) / "payload.lzma"
            subprocess.run([tool, "-e", "-o", out, path], check=True, capture_output=True)
            size = out.stat().st_size
        # 24-byte FFS header, DWORD-aligned sections and 8-byte FFS placement.
        footprint = 24 + (align(len(dep) + 4, 4) if dep else 0)
        footprint += align(len(data) + 4, 4) + 4 + 2 * (len(path.stem) + 1)
        footprint = align(footprint, 8)
        total += len(data)
        compressed += size
        used += footprint
        print(path.name, len(data), size, len(dep), footprint, sha256(data).hexdigest())
    print("PE bytes", total, "LZMA bytes", compressed)
    print("T7810 Dell DXE estimate", used, f"{used/1775000:.3%}", "remaining", 1775000 - used)
    print("T7810 parent FV compression proxy", compressed, f"{compressed/1360560:.3%}",
          "remaining proxy", 1360560 - compressed)
    assert used < 1775000 and compressed < 1360560


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--board", required=True, choices=("t5810", "t7810"))
    check(parser.parse_args().board)
