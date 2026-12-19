"""Compile WithTBU, NoTBU, Stage 5B and regression targets + OVMF harness & report LZMA footprint."""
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

MODES = ["real", "v4", "v3", "unlocked", "stage5b-real", "stage5c-notbu"]
LZMA_EXE = here.parents[1] / "toolchain/edk2/BaseTools/Bin/Win32/LzmaCompress.exe"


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


EXTRA = {"v3-tbu": 2, "v3-patched": 2, "v4-tbu": 1, "unlocked-tbu": 3, "stage5c-withtbu": 0}
for mode in sys.argv[1:] or MODES + list(EXTRA):
    tbu = 2 if mode == "v3-patched" else int(mode in EXTRA)
    active = int(mode.startswith("stage5c-"))
    hook = int(active or mode == "stage5b-real")
    idx = EXTRA[mode] if tbu else (0 if hook else MODES.index(mode))
    log = Path(f"compile-{mode}.txt")
    with log.open("wb") as f:
        subprocess.run(
            ["cmd.exe", "/c", "build.cmd", "-D", f"MOCK_PROFILE={idx}", "-D", f"F2_HOOK={hook}", "-D", f"ACTIVE={active}", "-D", f"TBU={tbu}"],
            stdout=f,
            stderr=subprocess.STDOUT,
            check=True,
        )
    assert "- Done -" in log.read_text(errors="ignore"), f"EDK2 build did not complete for {mode}"

    out_dir = here.parents[1] / f"toolchain/edk2/Build/T5810DxeP4V4_{idx}_{hook}_{active}_{tbu}/RELEASE_VS2022/X64"
    exe = out_dir / "T5810ModInitDxe.efi"
    if active and tbu:
        depex = out_dir / "DxePkg/T5810ModInitDxe/OUTPUT/T5810ModInitDxe.depex"
        if len(depex.read_bytes()) != 90:
            raise RuntimeError("Expected MP, CPU, SMBIOS and variable service dependencies")
        Path("bin").mkdir(exist_ok=True)
        shutil.copyfile(depex, "bin/WithTBU.depex")
    if active:
        link_map = (out_dir / "DxePkg/T5810ModInitDxe/OUTPUT/T5810ModInitDxe.map").read_text(errors="replace")
        for symbol in ("T5810HwWriteMsr64", "SafeWriteMsr64Asm", "T5810OcEngineApply",
                       "T5810ModConfigSave", "T5810ReBarApplyPrePciBus", "T5810S3FinalizeMsrThunk"):
            if symbol not in link_map:
                raise RuntimeError("Missing active driver symbol " + symbol)
    if hook and not active:
        link_map = (out_dir / "DxePkg/Stage5B/OUTPUT/T5810ModInitDxe.map").read_text(errors="replace")
        forbidden = ("T5810HwWrite", "T5810S3", "T5810OcEngine", "T5810ReBar",
                     "T5810Watchdog", "T5810ModConfigSave", "T5810NotifyBootHealthy")
        if ("T5810HotkeyHookInit" not in link_map or any(x in link_map for x in forbidden)
                or bytes.fromhex("0f30") in exe.read_bytes()):
            raise RuntimeError("Unexpected Stage 5B linkage or WRMSR byte sequence")
    dst = Path("bin") / mode / "T5810ModInitDxe.efi"
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, dst)
    if active:
        shutil.copyfile(exe, "T5810ModInitDxe-WithTBU.efi" if tbu else "T5810ModInitDxe-NoTBU.efi")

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
