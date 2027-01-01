"""Compile T5810Gui.efi for write-locked and mock targets and verify < 300 KiB LZMA size gate."""
import hashlib
import lzma
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

if not __debug__:
    raise RuntimeError("Build checks require Python assertions")

here = Path(__file__).resolve().parent
os.chdir(here)
subprocess.run([sys.executable, "classic_assets.py"], check=True)
subprocess.run([sys.executable, "-B", "board_fields.py"], check=True)
tools = next(root / "toolchain" for root in here.parents if (root / "toolchain/edk2/edksetup.bat").exists())

# Regenerate font header deterministically if absent.
if not (here / "GuiPkg/Font8x16.h").exists():
    subprocess.run([sys.executable, "gen_font.py"], check=True)

MODES = ["real", "v4", "v3", "unlocked", "1650"]
MAX_LZMA_BYTES = 300 * 1024  # Hard size gate: < 300 KiB LZMA-compressed
LZMA_EXE = tools / "edk2/BaseTools/Bin/Win32/LzmaCompress.exe"


def measure_lzma(efi_path: Path) -> tuple[int, int]:
    raw = efi_path.read_bytes()
    # Python LZMA (FORMAT_ALONE matches standard FFS LZMA stream header + dict)
    py_comp = lzma.compress(
        raw,
        format=lzma.FORMAT_ALONE,
        filters=[{"id": lzma.FILTER_LZMA1, "preset": 9, "dict_size": 1 << 23}],
    )
    edk_size = -1
    if LZMA_EXE.exists():
        with tempfile.TemporaryDirectory() as td:
            out_lzma = Path(td) / "out.lzma"
            subprocess.run(
                [str(LZMA_EXE), "-e", "-o", str(out_lzma), str(efi_path)],
                check=True,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
            edk_size = out_lzma.stat().st_size
    return edk_size, len(py_comp)


for mode in sys.argv[1:] or MODES:
    idx = MODES.index(mode)
    log = Path(f"compile-{mode}.txt")
    with log.open("wb") as f:
        subprocess.run(
            ["cmd.exe", "/c", "build.cmd", "-D", f"MOCK_PROFILE={idx}"],
            stdout=f,
            stderr=subprocess.STDOUT,
            check=True,
        )
    assert "- Done -" in log.read_text(errors="ignore"), f"EDK2 build did not complete for {mode}"

    exe = tools / f"edk2/Build/T5810GuiP3V5/RELEASE_VS2022/X64/T5810Gui.efi"
    dst = Path("bin") / mode / "EFI/BOOT/BOOTX64.EFI"
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, dst)
    if mode == "real":
        shutil.copyfile(exe, "T5810Gui.efi")

    raw_size = exe.stat().st_size
    edk_lzma, py_lzma = measure_lzma(exe)
    sha = hashlib.sha256(exe.read_bytes()).hexdigest()
    print(
        f"{mode:8s} raw={raw_size:6d} B ({raw_size/1024:5.1f} KiB)  "
        f"edk2_lzma={edk_lzma:6d} B ({edk_lzma/1024:5.1f} KiB)  "
        f"py_lzma={py_lzma:6d} B ({py_lzma/1024:5.1f} KiB)  sha256={sha}",
        flush=True,
    )
    eff_lzma = edk_lzma if edk_lzma > 0 else py_lzma
    assert eff_lzma < MAX_LZMA_BYTES, f"{mode} exceeded 300 KiB LZMA gate: {eff_lzma} B"
