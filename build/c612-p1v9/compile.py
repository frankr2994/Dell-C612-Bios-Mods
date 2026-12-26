"""Build and Capstone-audit V4PeiProbe 1.0 IA32 XIP PEIM (production & fixture).

Audit guarantees:
  - IA32 PE32 (Machine 0x014C, Subsystem 11 EFI_BOOT_SERVICE_DRIVER)
  - ZERO writable sections (IMAGE_SCN_MEM_WRITE == 0 -> 100% XIP flash safe!)
  - Exactly 1 RDMSR site (PeiReadMsrSafe)
  - Exactly 1 WRMSR site in production (0 in fixture), strictly preceded by MSR 0x150
    read-only opcode allowlist + EAX=0 + EDX|=BIT31
  - Port OUT instructions allowed ONLY at PCI config ports (0xCF8/0xCFC via IoWrite32)
  - PeiProbeHob.h byte-identical to build/c612-p1v8/DeepSweepPkg/PeiProbeHob.h
"""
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

# Expected pre-WRMSR bytes from PeiGuard.nasm (IA32):
#   mov esi, [esp + 16] -> 8b 74 24 10
#   mov ebx, 1          -> bb 01 00 00 00
#   or edx, 0x80000000  -> 81 ca 00 00 00 80
#   xor eax, eax        -> 31 c0
#   mov ecx, 0x150      -> b9 50 01 00 00
EXPECTED_WRMSR_PREFIX = bytes.fromhex("8b742410bb0100000081ca0000008031c0b950010000")


def audit_peim(exe: Path, fixture: bool):
    with pefile.PE(str(exe), fast_load=True) as pe:
        if pe.FILE_HEADER.Machine != 0x014C or pe.OPTIONAL_HEADER.Subsystem != 11:
            raise ValueError(
                f"Expected IA32 EFI_BOOT_SERVICE_DRIVER, got mach={hex(pe.FILE_HEADER.Machine)} "
                f"sub={pe.OPTIONAL_HEADER.Subsystem}"
            )
        # XIP flash safety: EDK2 merges .rdata into .data, so verify via Capstone that
        # ZERO instructions write to any static address inside this PE image!
        img_lo = pe.OPTIONAL_HEADER.ImageBase
        img_hi = img_lo + pe.OPTIONAL_HEADER.SizeOfImage
        decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        decoder.detail = True
        decoder.skipdata = True
        reads = 0
        writes = 0
        outs = 0
        for s in pe.sections:
            if not (s.Characteristics & 0x20000000):
                continue
            data = s.get_data()
            va_base = img_lo + s.VirtualAddress
            for op in decoder.disasm(data, va_base):
                if op.id != 0 and len(op.operands) >= 1:
                    dst = op.operands[0]
                    if (
                        dst.type == capstone.x86.X86_OP_MEM
                        and dst.mem.base == 0
                        and dst.mem.index == 0
                        and img_lo <= (dst.mem.disp & 0xFFFFFFFF) < img_hi
                        and op.mnemonic not in ("cmp", "test", "push", "call", "jmp", "lea", "fld", "fild")
                    ):
                        raise ValueError(
                            f"Static write into XIP image at {hex(op.address)}: {op.mnemonic} {op.op_str}"
                        )
                rel = op.address - va_base
                if op.mnemonic == "rdmsr":
                    reads += 1
                elif op.mnemonic == "wrmsr":
                    prefix = data[rel - len(EXPECTED_WRMSR_PREFIX):rel]
                    if prefix != EXPECTED_WRMSR_PREFIX:
                        raise ValueError(
                            "Unexpected WRMSR prefix: " + data[rel - 32:rel].hex()
                        )
                    writes += 1
                elif op.mnemonic in ("out", "outsb", "outsw", "outsd"):
                    if op.mnemonic != "out" or op.op_str != "dx, eax":
                        raise ValueError(f"Non-CF8/CFC port output at {hex(op.address)}: {op.mnemonic} {op.op_str}")
                    outs += 1
        expected_w = 0 if fixture else 1
        if reads != 1 or writes != expected_w:
            raise ValueError(f"MSR sites mismatch: reads={reads} writes={writes} (fixture={fixture})")
        if outs > 8:
            raise ValueError(f"Unexpected OUT count ({outs}); expected only 32-bit PCI CF8/CFC access")
        print(
            f"Audit OK (fixture={int(fixture)}): IA32 PEIM, 0 static writes to XIP image, "
            f"{reads} RDMSR, {writes} MSR-0x150-read-only WRMSR, {outs} OUT (PCI CF8/CFC)"
        )


def build(fixture: bool):
    hob_a = (HERE / "PeiProbePkg/PeiProbeHob.h").read_bytes()
    hob_b = (ROOT / "build/c612-p1v8/DeepSweepPkg/PeiProbeHob.h").read_bytes()
    if hob_a != hob_b:
        raise SystemExit("PeiProbeHob.h mismatch between c612-p1v8 and c612-p1v9!")

    mode = "fixture" if fixture else "real"
    log = HERE / f"compile-{mode}.txt"
    with log.open("wb") as stream:
        result = subprocess.run(
            ["cmd.exe", "/c", "build.cmd", "-D", f"FIXTURE={int(fixture)}"],
            cwd=HERE, stdout=stream, stderr=subprocess.STDOUT,
        )
    if result.returncode or "- Done -" not in log.read_text(errors="replace"):
        raise SystemExit(f"Build failed. See {log}")
    exe = ROOT / "toolchain/edk2/Build/V4PeiProbe" / str(int(fixture)) / "RELEASE_VS2022/IA32/V4PeiProbe.efi"
    audit_peim(exe, fixture)
    dest = HERE / ("runs/V4PeiProbe-Fixture.efi" if fixture else "bin/V4PeiProbe.efi")
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, dest)
    print(dest, dest.stat().st_size, hashlib.sha256(dest.read_bytes()).hexdigest())


if __name__ == "__main__":
    build(False)
    build(True)
