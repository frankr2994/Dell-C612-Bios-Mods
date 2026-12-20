"""Compile T5810ConfigLib + T5810ConfigTest.efi for [real, v4, v3, unlocked]."""
import os
import shutil
import subprocess
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
os.chdir(here)
subprocess.run([sys.executable, "gen_profile.py"], check=True)

MODES = ["real", "v4", "v3", "unlocked"]

for mode in sys.argv[1:] or MODES:
    idx = MODES.index(mode)
    log = Path(f"compile-{mode}.txt")
    with log.open("wb") as f:
        subprocess.run(["cmd.exe", "/c", "build.cmd", "-D", f"MOCK_PROFILE={idx}"], stdout=f, stderr=subprocess.STDOUT, check=True)
    assert "- Done -" in log.read_text(errors="ignore"), f"EDK2 build did not complete for {mode}"
    exe = Path("../../toolchain/edk2/Build/T5810ConfigP2V2/RELEASE_VS2022/X64/T5810ConfigTest.efi")
    dst = Path("bin") / mode / "EFI/BOOT/BOOTX64.EFI"
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, dst)
    if idx == 0:
        shutil.copyfile(exe, "T5810ConfigTest.efi")
    print(mode, exe.stat().st_size, flush=True)
