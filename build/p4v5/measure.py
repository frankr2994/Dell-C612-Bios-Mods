"""Measure PE images and estimate Dell FV occupancy without creating any FFS or ROM."""
from hashlib import sha256
from pathlib import Path
import subprocess
import tempfile
from uuid import UUID
from struct import unpack_from

here = Path(__file__).resolve().parent
edk = here.parents[1] / "toolchain/edk2"
tool = edk / "BaseTools/Bin/Win32/LzmaCompress.exe"
x64 = edk / "Build/T5810DxeP4V5/RELEASE_VS2022/X64"
policy = UUID("5810D505-C612-4A34-A501-202612200002").bytes_le
candidate = UUID("5810D505-C612-4A34-A501-202612200001").bytes_le
fault = UUID("5810D505-C612-4A34-A501-202612200003").bytes_le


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


def check():
    if not __debug__:
        raise RuntimeError("Verification requires assertions")
    init = (x64 / "DxePkg/T5810ModInitDxe/OUTPUT/T5810ModInitDxe.depex").read_bytes()
    driver = (x64 / "NvmeUpstream/NvmExpressDxe/OUTPUT/T5810NvmExpressDxe.depex").read_bytes()
    assert driver == bytes([2]) + policy + bytes([8])
    assert len(init) == 90 and init.endswith(bytes([3, 3, 3, 3, 8])) and policy not in init
    total = compressed = used = 0
    for path, dep in [(here.parent / "p3v4/T5810Gui.efi", b""),
                      (here / "T5810ModInitDxe.efi", init),
                      (here / "T5810NvmExpressDxe.efi", driver)]:
        data = path.read_bytes()
        assert data.startswith(b"MZ")
        if dep == driver:
            assert candidate in data and policy in data and fault not in data
            test = (here / "bin/harness" / path.name).read_bytes()
            assert binding_version(data) == 0x10 and binding_version(test) == 0x11
            assert candidate in test and policy in test
        if dep == init:
            assert policy in data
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
    free = 1775000
    print("PE bytes", total, "LZMA bytes", compressed, "LZMA/free", f"{compressed/free:.3%}")
    for label, extra in [("NoTBU", 0), ("WithTBU", align(24 + 4 + 34816, 8))]:
        print(label, "estimated Dell bytes", used + extra, f"{(used+extra)/free:.3%}",
              "estimated free", free - used - extra)
        assert used + extra < free


if __name__ == "__main__":
    check()
