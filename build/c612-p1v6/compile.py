"""Build and audit both the UD4P V4MailboxProbe EFI app and a no-WRMSR QEMU fixture."""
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

# Exact pre-WRMSR instruction bytes from Guard.nasm:
#   mov r9d, 1           -> 41 b9 01 00 00 00
#   mov edx, r8d         -> 44 89 c2
#   or edx, 0x80000000   -> 81 ca 00 00 00 80
#   xor eax, eax         -> 31 c0
#   mov ecx, 0x150       -> b9 50 01 00 00
EXPECTED_WRMSR_PREFIX = bytes.fromhex("41b9010000004489c281ca0000008031c0b950010000")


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
                    prefix = data[op.address - len(EXPECTED_WRMSR_PREFIX):op.address]
                    if prefix != EXPECTED_WRMSR_PREFIX:
                        raise ValueError("Unexpected WRMSR site: " + data[op.address - 32:op.address].hex())
                    writes += 1
                reads += op.mnemonic == "rdmsr"
        if reads != 1 or writes != int(not fixture):
            raise ValueError(f"MSR sites: {reads} reads, {writes} writes")
        print(f"Audit OK: {reads} RDMSR, {writes} WRMSR (MSR 0x150 read-only allowlist), no OUT")


def build(fixture):
    mode = "fixture" if fixture else "real"
    log = HERE / f"compile-{mode}.txt"
    with log.open("wb") as stream:
        result = subprocess.run(["cmd.exe", "/c", "build.cmd", "-D", f"FIXTURE={int(fixture)}"],
                                cwd=HERE, stdout=stream, stderr=subprocess.STDOUT)
    if result.returncode or "- Done -" not in log.read_text(errors="replace"):
        raise SystemExit(f"Build failed. See {log}")
    exe = ROOT / "toolchain/edk2/Build/V4MailboxProbe" / str(int(fixture)) / "RELEASE_VS2022/X64/V4MailboxProbe.efi"
    audit(exe, fixture)
    dest = HERE / ("runs/Fixture.efi" if fixture else "bin/ud4p/V4MailboxProbe.efi")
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
