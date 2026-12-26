"""Build and Capstone-audit both V4DeepSweep 1.0 production and QEMU fixture EFI apps."""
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

# Site 1 (MailboxReadCmdSafe): MSR 0x150, EAX=0, EDX=r8d|BIT31 (read-only opcodes allowlisted)
EXPECTED_MBOX_PREFIX = bytes.fromhex("41b9010000004489c281ca0000008031c0b950010000")
# Site 2 (MicroTestWriteSafe): MSRs {0x199, 0x1AC, 0x1AE, 0x150(cmd=0x11)} allowlisted
EXPECTED_MICRO_PREFIX = bytes.fromhex("41b90100000089d048c1ea20")


def audit(exe, fixture):
    with pefile.PE(str(exe), fast_load=True) as pe:
        if pe.FILE_HEADER.Machine != 0x8664 or pe.OPTIONAL_HEADER.Subsystem != 10:
            raise ValueError("Expected an x64 EFI application")
        decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
        decoder.skipdata = True
        reads = 0
        mbox_writes = 0
        micro_writes = 0
        for s in pe.sections:
            if not s.Characteristics & 0x20000000:
                continue
            data = s.get_data()
            for op in decoder.disasm(data, 0):
                if op.mnemonic in ("out", "outsb", "outsw", "outsd"):
                    raise ValueError(f"Port output instruction '{op.mnemonic}' found at {hex(op.address)}")
                if op.mnemonic == "wrmsr":
                    p1 = data[op.address - len(EXPECTED_MBOX_PREFIX):op.address]
                    p2 = data[op.address - len(EXPECTED_MICRO_PREFIX):op.address]
                    if p1 == EXPECTED_MBOX_PREFIX:
                        mbox_writes += 1
                    elif p2 == EXPECTED_MICRO_PREFIX:
                        micro_writes += 1
                    else:
                        raise ValueError("Unexpected WRMSR site: " + data[op.address - 32:op.address].hex())
                elif op.mnemonic == "rdmsr":
                    reads += 1
        expected_w = 0 if fixture else 1
        if reads != 1 or mbox_writes != expected_w or micro_writes != expected_w:
            raise ValueError(
                f"MSR sites mismatch: reads={reads} mbox_w={mbox_writes} micro_w={micro_writes} (fixture={fixture})"
            )
        print(
            f"Audit OK (fixture={int(fixture)}): {reads} RDMSR, {mbox_writes} OCMB-read WRMSR, "
            f"{micro_writes} gated-micro WRMSR, 0 OUT"
        )


def build(fixture):
    mode = "fixture" if fixture else "real"
    log = HERE / f"compile-{mode}.txt"
    with log.open("wb") as stream:
        result = subprocess.run(
            ["cmd.exe", "/c", "build.cmd", "-D", f"FIXTURE={int(fixture)}"],
            cwd=HERE, stdout=stream, stderr=subprocess.STDOUT,
        )
    if result.returncode or "- Done -" not in log.read_text(errors="replace"):
        raise SystemExit(f"Build failed. See {log}")
    exe = ROOT / "toolchain/edk2/Build/V4DeepSweep" / str(int(fixture)) / "RELEASE_VS2022/X64/V4DeepSweep.efi"
    audit(exe, fixture)
    dest = HERE / ("runs/Fixture.efi" if fixture else "bin/ud4p/V4DeepSweep.efi")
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
