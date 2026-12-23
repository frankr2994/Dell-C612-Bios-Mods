"""Build a board-scoped read-only turbo and clock probe. Keep all EFI files local."""
import argparse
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

BOARDS = {"ud4p": 99, "t5810": 5810, "t7810": 7810}


def audit(exe):
    pe = pefile.PE(str(exe), fast_load=True)
    if pe.FILE_HEADER.Machine != 0x8664 or pe.OPTIONAL_HEADER.Subsystem != 10:
        raise ValueError("Expected an X64 EFI application")
    decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    decoder.skipdata = True
    reads = 0
    for section in pe.sections:
        if section.Characteristics & 0x20000000:
            for op in decoder.disasm(section.get_data(), section.VirtualAddress):
                if op.mnemonic in ("wrmsr", "out", "outsb", "outsw", "outsd"):
                    raise ValueError(f"Unexpected {op.mnemonic} at {op.address:#x}")
                reads += op.mnemonic == "rdmsr"
    if reads != 1:
        raise ValueError(f"Expected a single guarded RDMSR site, got {reads}")
    print("X64 EFI audit passed, one RDMSR site, no WRMSR or port OUT")


def build(board, fixture):
    model = BOARDS[board]
    variant = "fixture" if fixture else "real"
    log = HERE / f"compile-{board}-{variant}.txt"
    with log.open("wb") as stream:
        result = subprocess.run(["cmd.exe", "/c", "build.cmd", "-D", f"V4_BOARD={model}",
                                 "-D", f"V4_TEST={int(fixture)}"], cwd=HERE, stdout=stream,
                                stderr=subprocess.STDOUT)
    if result.returncode or "- Done -" not in log.read_text(errors="replace"):
        raise SystemExit(f"EDK2 build failed. See {log}")
    exe = ROOT / "toolchain/edk2/Build/V4TurboProbe" / str(model) / str(int(fixture)) / "RELEASE_VS2022/X64/V4TurboProbe.efi"
    audit(exe)
    if fixture:
        dest = HERE / "runs" / board / "V4Fixture.efi"
    else:
        dest = HERE / "bin" / board / exe.name
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, dest)
    if not fixture:
        boot = dest.parent / "EFI/BOOT/BOOTX64.EFI"
        boot.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(dest, boot)
        assert boot.read_bytes() == dest.read_bytes()
    print(f"{dest} {dest.stat().st_size} bytes sha256={hashlib.sha256(dest.read_bytes()).hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--board", choices=BOARDS, required=True)
    parser.add_argument("--fixture", action="store_true", help="QEMU-only synthetic decoder checks")
    args = parser.parse_args()
    build(args.board, args.fixture)
