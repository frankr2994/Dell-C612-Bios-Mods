"""Build and audit both the UD4P shell application and a no-WRMSR QEMU fixture."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "toolchain/python"))
import capstone
import pefile


def audit(exe, fixture):
    with pefile.PE(str(exe), fast_load=True) as pe:
        if pe.FILE_HEADER.Machine != 0x8664 or pe.OPTIONAL_HEADER.Subsystem != 10:
            raise ValueError("Expected an x64 EFI application")
        decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
        decoder.skipdata = True
        reads = writes = 0
        for s in pe.sections:
            if not s.Characteristics & 0x20000000:
                continue
            data = s.get_data()
            for op in decoder.disasm(data, 0):
                if op.mnemonic in ("out", "outsb", "outsw", "outsd"):
                    raise ValueError("Port output found")
                if op.mnemonic == "wrmsr":
                    # movzx edx,cl / shl edx,31 / xor eax,eax / mov ecx,1AC
                    if data[op.address-13:op.address] != bytes.fromhex("0fb6d1c1e21f31c0b9ac010000"):
                        raise ValueError("Unexpected write site " + data[op.address-16:op.address].hex())
                    writes += 1
                reads += op.mnemonic == "rdmsr"
        if reads != 1 or writes != int(not fixture):
            raise ValueError(f"MSR sites: {reads} reads, {writes} writes")
        print(f"Audit OK: {reads} RDMSR, {writes} WRMSR, no OUT")


def build(fixture):
    mode = "fixture" if fixture else "real"
    log = HERE / f"compile-{mode}.txt"
    with log.open("wb") as stream:
        result = subprocess.run(["cmd.exe", "/c", "build.cmd", "-D", f"FIXTURE={int(fixture)}"],
                                cwd=HERE, stdout=stream, stderr=subprocess.STDOUT)
    if result.returncode or "- Done -" not in log.read_text(errors="replace"):
        raise SystemExit(f"Build failed. See {log}")
    exe = ROOT / "toolchain/edk2/Build/V4TurboTest" / str(int(fixture)) / "RELEASE_VS2022/X64/V4TurboTest.efi"
    audit(exe, fixture)
    dest = HERE / ("runs/Fixture.efi" if fixture else "bin/ud4p/V4TurboTest.efi")
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, dest)
    if not fixture:
        boot = dest.parent / "EFI/BOOT/BOOTX64.EFI"
        boot.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(dest, boot)
        assert dest.read_bytes() == boot.read_bytes()
    print(dest, dest.stat().st_size, hashlib.sha256(dest.read_bytes()).hexdigest())


if __name__ == "__main__":
    build(False)
    build(True)
