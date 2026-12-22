"""Compile a selected C612 ConfigLib and its test application."""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
MODES = ["real", "v4", "v3", "unlocked"]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--board", required=True, choices=("t5810", "t7810"))
parser.add_argument("modes", nargs="*")
args = parser.parse_args()
os.chdir(here)
subprocess.run([sys.executable, "gen_profile.py", "--board", args.board], check=True)

for mode in args.modes or MODES:
    idx = MODES.index(mode)
    log = Path(f"compile-{args.board}-{mode}.txt")
    with log.open("wb") as f:
        subprocess.run(["cmd.exe", "/c", "build.cmd", "-D", f"C612_BOARD={args.board[1:]}",
                        "-D", f"MOCK_PROFILE={idx}"], stdout=f, stderr=subprocess.STDOUT, check=True)
    assert "- Done -" in log.read_text(errors="ignore"), f"EDK2 build did not complete for {mode}"
    exe = Path(f"../../toolchain/edk2/Build/C612Config/{args.board[1:]}/RELEASE_VS2022/X64/C612ConfigTest.efi")
    dst = Path("bin") / args.board / mode / "EFI/BOOT/BOOTX64.EFI"
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, dst)
    if idx == 0:
        shutil.copyfile(exe, Path("bin") / args.board / "C612ConfigTest.efi")
    print(mode, exe.stat().st_size, flush=True)
