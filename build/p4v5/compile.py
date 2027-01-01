"""Compile offline write-locked DXE, NVMe driver, mock regression targets + OVMF harness & report LZMA footprint."""
from prepare_nvme import EDK, prepare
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

subprocess.run([sys.executable, "-B", str(here.parent / "p3v5/board_fields.py")], check=True)
prepare()
MODES = ["real", "v4", "v3", "unlocked"]
LZMA_EXE = EDK / "BaseTools/Bin/Win32/LzmaCompress.exe"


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


EXTRA = {"v3-tbu": 2, "v3-patched": 2, "v4-tbu": 1, "unlocked-tbu": 3}
for mode in sys.argv[1:] or MODES + list(EXTRA):
    tbu = 2 if mode == "v3-patched" else int(mode in EXTRA)
    idx = EXTRA[mode] if tbu else MODES.index(mode)
    log = Path(f"compile-{mode}.txt")
    with log.open("wb") as f:
        subprocess.run(
            ["cmd.exe", "/c", "build.cmd", "-D", f"MOCK_PROFILE={idx}", "-D", f"TBU={tbu}"],
            stdout=f,
            stderr=subprocess.STDOUT,
            check=True,
        )
    assert "- Done -" in log.read_text(errors="ignore"), f"EDK2 build did not complete for {mode}"

    out_dir = EDK / "Build/T5810DxeSetup35/RELEASE_VS2022/X64"
    exe = out_dir / "T5810ModInitDxe.efi"
    if idx in (0, 3) and not tbu:
        nv = out_dir / "T5810NvmExpressDxe.efi"
        target = Path("bin/harness") if idx else here
        target.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(nv, target / nv.name)
        print(f"{mode} NVMe raw={nv.stat().st_size} LZMA={measure_lzma(nv)[0]}", flush=True)
        if idx == 0:
            shutil.copyfile(exe, here / exe.name)
    dst = Path("bin") / mode / "T5810ModInitDxe.efi"
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, dst)
    # Copy OVMF test harness & stub GUI from unlocked build (MOCK_PROFILE=3)
    if idx == 3 and not tbu:
        hdir = Path("bin/harness")
        hdir.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(out_dir / "T5810DxeHarness.efi", hdir / "T5810DxeHarness.efi")
        shutil.copyfile(out_dir / "T5810StubGui.efi", hdir / "T5810StubGui.efi")

    raw_size = exe.stat().st_size
    edk_lzma, py_lzma = measure_lzma(exe)
    sha = hashlib.sha256(exe.read_bytes()).hexdigest()
    print(
        f"{mode:8s} raw={raw_size:6d} B ({raw_size/1024:5.1f} KiB)  "
        f"edk2_lzma={edk_lzma:6d} B ({edk_lzma/1024:5.1f} KiB)  "
        f"py_lzma={py_lzma:6d} B ({py_lzma/1024:5.1f} KiB)  sha256={sha}",
        flush=True,
    )
