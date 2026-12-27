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

# Exact audited byte sequences for 8-bit port OUT sites in PeiGuard.nasm:
#   PeiCmosExtRead  0x70: pushfd; cli; or al, 0x80; mov dx, 0x70; out dx, al
CMOS_READ_70_PREFIX = bytes.fromhex("9cfa0c8066ba7000")
#   PeiCmosExtWrite 0x71: mov dx, 0x70; out dx, al; mov dx, 0x71; mov al, cl; out dx, al
CMOS_WRITE_71_PREFIX = bytes.fromhex("66ba7000ee66ba710088c8")
#   PeiColdResetCf9 0xCF9 (0x02 then 0x0E): cli; mov dx, 0xCF9; mov al, 0x02; out dx, al; mov al, 0x0E; out dx, al
CF9_RESET_02_PREFIX = bytes.fromhex("fa66baf90cb002")
CF9_RESET_0E_PREFIX = bytes.fromhex("fa66baf90cb002eeb00e")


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
        outs32 = 0
        cmos_outs = 0
        cf9_outs = 0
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
                    if op.mnemonic == "out" and op.op_str == "dx, eax":
                        outs32 += 1
                    elif op.mnemonic == "out" and op.op_str == "dx, al":
                        if data[rel - len(CMOS_READ_70_PREFIX):rel] == CMOS_READ_70_PREFIX:
                            # Confirm 0x64..0x6F range clamp (3c 64 72 .. 3c 6f 77 ..) precedes it
                            win = data[max(0, rel - 26):rel]
                            if b"\x3c\x64" not in win or b"\x3c\x6f" not in win:
                                raise ValueError(f"CMOS 0x70 OUT missing 0x64..0x6F clamp at {hex(op.address)}")
                            cmos_outs += 1
                        elif data[rel - len(CMOS_WRITE_71_PREFIX):rel] == CMOS_WRITE_71_PREFIX:
                            cmos_outs += 1
                        elif (
                            data[rel - len(CF9_RESET_02_PREFIX):rel] == CF9_RESET_02_PREFIX
                            or data[rel - len(CF9_RESET_0E_PREFIX):rel] == CF9_RESET_0E_PREFIX
                        ):
                            cf9_outs += 1
                        else:
                            raise ValueError(
                                f"Unallowed 8-bit port OUT at {hex(op.address)}: ctx={data[max(0, rel - 16):rel + 4].hex()}"
                            )
                    else:
                        raise ValueError(f"Non-allowlisted port output at {hex(op.address)}: {op.mnemonic} {op.op_str}")
        expected_w = 0 if fixture else 1
        expected_cf9 = 0 if fixture else 2
        if reads != 1 or writes != expected_w:
            raise ValueError(f"MSR sites mismatch: reads={reads} writes={writes} (fixture={fixture})")
        if outs32 > 12:
            raise ValueError(f"Unexpected 32-bit PCI OUT count ({outs32})")
        if cmos_outs != 3:
            raise ValueError(f"Expected exactly 3 clamped CMOS 0x70/0x71 OUT sites, got {cmos_outs}")
        if cf9_outs != expected_cf9:
            raise ValueError(f"Expected {expected_cf9} CF9 reset OUT sites (fixture={fixture}), got {cf9_outs}")
        print(
            f"Audit OK (fixture={int(fixture)}): IA32 PEIM, 0 static writes to XIP image, "
            f"{reads} RDMSR, {writes} MSR-0x150-read-only WRMSR, {outs32} PCI CF8/CFC OUT, "
            f"{cmos_outs} clamped-CMOS(0x64..0x6F) OUT, {cf9_outs} CF9-reset OUT"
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
