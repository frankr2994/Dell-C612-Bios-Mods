"""Compile T5810ConfigLib + T5810ConfigTest.efi for [real, v4, v3, unlocked]."""
import os
import shutil
import subprocess
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
os.chdir(here)
subprocess.run([sys.executable, "gen_profile.py"], check=True)

flags_path = Path("ConfigLib/Include/T5810BuildFlags.h")
PROD_HEADER = """/** @file
  Production safety defaults for T5810ConfigLib.
  Real-hardware NVRAM writes remain DISABLED until live T5810 hardware
  validation, backups, and recovery testing are complete.
**/

#ifndef T5810_BUILD_FLAGS_H_
#define T5810_BUILD_FLAGS_H_

#define T5810_ALLOW_REAL_NVRAM_WRITE  0
#define T5810_OVMF_MOCK_BUILD         0
#define T5810_TEST_PROFILE            0

#endif // T5810_BUILD_FLAGS_H_
"""

MODES = ["real", "v4", "v3", "unlocked"]

try:
    for mode in sys.argv[1:] or MODES:
        idx = MODES.index(mode)
        if idx == 0:
            flags_path.write_text(PROD_HEADER, encoding="utf-8", newline="\n")
        else:
            flags_path.write_text(
                "#ifndef T5810_BUILD_FLAGS_H_\n"
                "#define T5810_BUILD_FLAGS_H_\n"
                "#define T5810_ALLOW_REAL_NVRAM_WRITE  0\n"
                "#define T5810_OVMF_MOCK_BUILD         1\n"
                f"#define T5810_TEST_PROFILE            {idx}\n"
                "#endif\n",
                encoding="utf-8",
                newline="\n",
            )
        log = Path(f"compile-{mode}.txt")
        with log.open("wb") as f:
            subprocess.run(["cmd.exe", "/c", "build.cmd"], stdout=f, stderr=subprocess.STDOUT, check=True)
        assert "- Done -" in log.read_text(errors="ignore"), f"EDK2 build did not complete for {mode}"
        exe = Path("../../toolchain/edk2/Build/T5810ConfigP2V1/RELEASE_VS2022/X64/T5810ConfigTest.efi")
        dst = Path("bin") / mode / "EFI/BOOT/BOOTX64.EFI"
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(exe, dst)
        if idx == 0:
            shutil.copyfile(exe, "T5810ConfigTest.efi")
        print(mode, exe.stat().st_size, flush=True)
finally:
    flags_path.write_text(PROD_HEADER, encoding="utf-8", newline="\n")
