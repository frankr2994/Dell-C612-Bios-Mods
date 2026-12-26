"""Build and Capstone-audit UD4PModDxe 1.0 (production X64 DXE driver & OVMF test fixture)."""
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

# Site 1 (Ud4pMailboxReadCmdSafe): MSR 0x150 read-only opcodes allowlisted, EAX=0, EDX=r8d|BIT31
EXPECTED_MBOX_PREFIX = bytes.fromhex("41b9010000004489c281ca0000008031c0b950010000")
# Site 2 (Ud4pWriteMsrSafe): allowlisted {0x079, 0x08B(0), 0x0E2, 0x199, 0x1AC, 0x1AD, 0x1AE, 0x620}
EXPECTED_WRITE_PREFIX = bytes.fromhex("41b90100000089d048c1ea20")


def audit(exe: Path, fixture: bool):
    with pefile.PE(str(exe), fast_load=True) as pe:
        if pe.FILE_HEADER.Machine != 0x8664 or pe.OPTIONAL_HEADER.Subsystem != 11:
            raise ValueError(
                f"Expected X64 EFI_BOOT_SERVICE_DRIVER (11), got mach={hex(pe.FILE_HEADER.Machine)} "
                f"sub={pe.OPTIONAL_HEADER.Subsystem}"
            )
        decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
        decoder.skipdata = True
        reads = 0
        mbox_w = 0
        lab_w = 0
        for s in pe.sections:
            if not (s.Characteristics & 0x20000000):
                continue
            data = s.get_data()
            for op in decoder.disasm(data, 0):
                if op.mnemonic in ("out", "outsb", "outsw", "outsd"):
                    raise ValueError(f"Port output '{op.mnemonic}' found at {hex(op.address)}")
                if op.mnemonic == "rdmsr":
                    reads += 1
                elif op.mnemonic == "wrmsr":
                    p1 = data[op.address - len(EXPECTED_MBOX_PREFIX):op.address]
                    p2 = data[op.address - len(EXPECTED_WRITE_PREFIX):op.address]
                    if p1 == EXPECTED_MBOX_PREFIX:
                        mbox_w += 1
                    elif p2 == EXPECTED_WRITE_PREFIX:
                        lab_w += 1
                    else:
                        raise ValueError("Unexpected WRMSR prefix: " + data[op.address - 32:op.address].hex())
        expected_w = 0 if fixture else 1
        if reads != 1 or mbox_w != expected_w or lab_w != expected_w:
            raise ValueError(
                f"MSR sites mismatch (fixture={fixture}): reads={reads} mbox_w={mbox_w} lab_w={lab_w}"
            )
        print(
            f"Audit OK (fixture={int(fixture)}): X64 DXE_DRIVER, {reads} RDMSR, "
            f"{mbox_w} OCMB-read WRMSR, {lab_w} allowlisted-lab WRMSR, 0 OUT"
        )


def build(fixture: bool):
    hob_a = (HERE / "Ud4pLabPkg/PeiProbeHob.h").read_bytes()
    hob_b = (ROOT / "build/c612-p1v9/PeiProbePkg/PeiProbeHob.h").read_bytes()
    if hob_a != hob_b:
        raise SystemExit("PeiProbeHob.h mismatch with build/c612-p1v9!")

    mode = "fixture" if fixture else "real"
    log = HERE / f"compile-{mode}.txt"
    with log.open("wb") as stream:
        res = subprocess.run(
            ["cmd.exe", "/c", "build.cmd", "-D", f"FIXTURE={int(fixture)}"],
            cwd=HERE, stdout=stream, stderr=subprocess.STDOUT,
        )
    if res.returncode or "- Done -" not in log.read_text(errors="replace"):
        raise SystemExit(f"Build failed (fixture={int(fixture)}). See {log}")
    exe = ROOT / "toolchain/edk2/Build/UD4PModDxe" / str(int(fixture)) / "RELEASE_VS2022/X64/UD4PModDxe.efi"
    audit(exe, fixture)
    dest = HERE / ("runs/UD4PModDxe-Fixture.efi" if fixture else "bin/UD4PModDxe.efi")
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, dest)
    print(dest, dest.stat().st_size, hashlib.sha256(dest.read_bytes()).hexdigest())
    if fixture:
        loader = ROOT / "toolchain/edk2/Build/UD4PModDxe/1/RELEASE_VS2022/X64/Ud4pTestLoader.efi"
        ldest = HERE / "runs/Ud4pTestLoader.efi"
        shutil.copyfile(loader, ldest)
        print(ldest, ldest.stat().st_size, hashlib.sha256(ldest.read_bytes()).hexdigest())


if __name__ == "__main__":
    build(False)
    build(True)
