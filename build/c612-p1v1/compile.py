"""Build the read-only C612Probe for the selected board."""
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--board", required=True, choices=("t5810", "t7810"))
args = parser.parse_args()
model = args.board[1:]
subprocess.run([sys.executable, HERE.parent / "c612-p2v1/gen_profile.py",
                "--board", args.board], check=True)
log = HERE / f"compile-{args.board}.txt"
with log.open("wb") as stream:
    result = subprocess.run(["cmd.exe", "/c", "build.cmd", "-D", f"C612_BOARD={model}"],
                            cwd=HERE, stdout=stream, stderr=subprocess.STDOUT)
if result.returncode or "- Done -" not in log.read_text(errors="replace"):
    raise SystemExit(f"EDK2 build failed. See {log}")
exe = HERE.parents[1] / f"toolchain/edk2/Build/C612Probe/{model}/RELEASE_VS2022/X64/C612Probe.efi"
out = HERE / "bin" / args.board
boot = out / "EFI/BOOT"
boot.mkdir(parents=True, exist_ok=True)
shutil.copyfile(exe, boot / "BOOTX64.EFI")
shutil.copyfile(exe, out / "C612Probe.efi")
print(f"{args.board}: {exe.stat().st_size} bytes")
