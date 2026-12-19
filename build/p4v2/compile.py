"""Compile T5810ModInitDxe.efi for [real, v4, v3, unlocked] + OVMF harness & report LZMA footprint."""
import hashlib
import lzma
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

here = Path(__file__).resolve().parent
os.chdir(here)

MODES = ["real", "v4", "v3", "unlocked", "stage5b-real"]
LZMA_EXE = here.parents[1] / "toolchain/edk2/BaseTools/Bin/Win32/LzmaCompress.exe"
GUI_EFI = here.parent / "p3v1/T5810Gui.efi"
DELL_DXE_FV_FREE_BYTES = 1775000  # 1.69 MiB aligned free bytes in Dell DXE FV (BDB6C5ED)


def measure_lzma(efi_path: Path) -> tuple[int, int]:
    raw = efi_path.read_bytes()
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


real_edk_lzma = None

for mode in sys.argv[1:] or MODES:
    hook = int(mode == "stage5b-real")
    idx = 0 if hook else MODES.index(mode)
    log = Path(f"compile-{mode}.txt")
    with log.open("wb") as f:
        subprocess.run(
            ["cmd.exe", "/c", "build.cmd", "-D", f"MOCK_PROFILE={idx}", "-D", f"F2_HOOK={hook}"],
            stdout=f,
            stderr=subprocess.STDOUT,
            check=True,
        )
    assert "- Done -" in log.read_text(errors="ignore"), f"EDK2 build did not complete for {mode}"

    out_dir = here.parents[1] / f"toolchain/edk2/Build/T5810DxeP4V2_{idx}_{hook}/RELEASE_VS2022/X64"
    exe = out_dir / "T5810ModInitDxe.efi"
    if hook:
        link_map = (out_dir / "DxePkg/Stage5B/OUTPUT/T5810ModInitDxe.map").read_text(errors="replace")
        forbidden = ("T5810HwWrite", "T5810S3", "T5810OcEngine", "T5810ReBar",
                     "T5810Watchdog", "T5810ModConfigSave", "T5810NotifyBootHealthy")
        if ("T5810HotkeyHookInit" not in link_map or any(x in link_map for x in forbidden)
                or bytes.fromhex("0f30") in exe.read_bytes()):
            raise RuntimeError("Unexpected Stage 5B linkage or WRMSR byte sequence")
    dst = Path("bin") / mode / "T5810ModInitDxe.efi"
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, dst)
    if idx == 0:
        shutil.copyfile(exe, "T5810ModInitDxe-Stage5B.efi" if hook else "T5810ModInitDxe.efi")

    # Copy OVMF test harness & stub GUI from unlocked build (MOCK_PROFILE=3)
    if idx == 3:
        hdir = Path("bin/harness")
        hdir.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(out_dir / "T5810DxeHarness.efi", hdir / "T5810DxeHarness.efi")
        shutil.copyfile(out_dir / "T5810StubGui.efi", hdir / "T5810StubGui.efi")

    raw_size = exe.stat().st_size
    edk_lzma, py_lzma = measure_lzma(exe)
    sha = hashlib.sha256(exe.read_bytes()).hexdigest()
    if idx == 0 and not hook:
        real_edk_lzma = edk_lzma
    print(
        f"{mode:8s} raw={raw_size:6d} B ({raw_size/1024:5.1f} KiB)  "
        f"edk2_lzma={edk_lzma:6d} B ({edk_lzma/1024:5.1f} KiB)  "
        f"py_lzma={py_lzma:6d} B ({py_lzma/1024:5.1f} KiB)  sha256={sha}",
        flush=True,
    )

if real_edk_lzma is not None and GUI_EFI.exists():
    gui_raw = GUI_EFI.stat().st_size
    gui_edk, _ = measure_lzma(GUI_EFI)
    comb_raw = Path("T5810ModInitDxe.efi").stat().st_size + gui_raw
    comb_lzma = real_edk_lzma + gui_edk
    pct = (comb_lzma / DELL_DXE_FV_FREE_BYTES) * 100.0
    print(
        f"\nCOMBINED (T5810Gui.efi + T5810ModInitDxe.efi):\n"
        f"  Uncompressed : {comb_raw:6d} B ({comb_raw/1024:5.1f} KiB)\n"
        f"  EDK2 LZMA    : {comb_lzma:6d} B ({comb_lzma/1024:5.1f} KiB) "
        f"= {pct:.2f}% of Dell DXE FV free space ({DELL_DXE_FV_FREE_BYTES} B / 1.69 MiB)",
        flush=True,
    )
