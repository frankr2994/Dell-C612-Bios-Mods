"""Boot C612ConfigTest.efi in an isolated QEMU Q35/TCG OVMF guest and assert all Phase 2 tests."""
import argparse
import hashlib
import os
import subprocess
import sys
import time
from pathlib import Path

here = Path(__file__).resolve().parent
os.chdir(here)
sys.path.insert(0, str(here.parents[1] / "toolchain/python"))
from pyfatfs.PyFat import PyFat
from pyfatfs.PyFatFS import PyFatFS

q = Path(os.environ["ProgramFiles"]) / "qemu"
code = q / "share/edk2-x86_64-code.fd"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--board", required=True, choices=("t5810", "t7810"))
parser.add_argument("modes", nargs="*")
args = parser.parse_args()
modes = args.modes or ["real", "v4", "v3", "unlocked"]

# Empty 4 MiB OVMF varstore template (matches build/p1v2/run.py).
HEADER = bytes.fromhex(
    "00" * 16 + "8d2bf1ff96768b4ca9852747075b4f50"
    "00400800000000005f465648360c0400480078ab0000000284000000001000000000000000000000"
    "782cf3aa7b949a43a1802e144ec37792b8ff03005afe000000000000"
)
FTW = bytes.fromhex("2b29589e687c7d49a0ce6500fd9f1b952caf2c64feffffffe00f000000000000")
assert 4194304 - code.stat().st_size == 0x84000 and len(HEADER) == 100


def run_mode(mode: str) -> None:
    assert mode in ["real", "v4", "v3", "unlocked"]
    out = Path("runs") / args.board / mode
    out.mkdir(exist_ok=True, parents=True)
    exe = Path("bin") / args.board / mode / "EFI/BOOT/BOOTX64.EFI"
    disk = out / "test.img"
    nv = out / "vars.fd"

    nv.write_bytes((HEADER.ljust(0x41000, b"\xff") + FTW).ljust(0x84000, b"\xff"))
    with disk.open("wb") as f:
        f.truncate(64 << 20)
    p = PyFat()
    p.mkfs(str(disk), 32, label="CFG2TEST", volume_id=58102)
    p.close()
    with PyFatFS(str(disk)) as fs:
        fs.makedirs("EFI/BOOT")
        fs.writebytes("EFI/BOOT/BOOTX64.EFI", exe.read_bytes())

    command = [
        str(q / "qemu-system-x86_64.exe"),
        "-machine", "q35,accel=tcg",
        "-cpu", "qemu64",
        "-vga", "std",
        "-debugcon", "file:debug.txt",
        "-global", "isa-debugcon.iobase=0x402",
        "-m", "512",
        "-net", "none",
        "-display", "none",
        "-monitor", "stdio",
        "-serial", "file:serial.txt",
        "-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={code}",
        "-drive", "if=pflash,format=raw,unit=1,file=vars.fd",
        "-drive", "if=none,id=boot,format=raw,file=test.img",
        "-device", "qemu-xhci",
        "-device", "usb-storage,drive=boot,bootindex=1",
    ]

    with open(out / "qemu.txt", "wb") as log:
        proc = subprocess.Popen(command, cwd=out, stdin=subprocess.PIPE, stdout=log, stderr=log)
        try:
            for tick in range(90):
                time.sleep(1)
                if proc.poll() is not None:
                    raise RuntimeError((out / "qemu.txt").read_text()[-500:])
                if tick > 5 and tick % 2 == 0:
                    raw_disk = disk.read_bytes()
                    if b"END C612CONFIG status=OK" in raw_disk or b"END C612CONFIG status=FAIL" in raw_disk:
                        break
            proc.stdin.write(b"quit\n")
            proc.stdin.flush()
            proc.wait(timeout=10)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()

    assert b"ASSERT " not in (out / "debug.txt").read_bytes(), f"OVMF ASSERT in {mode}"
    with PyFatFS(str(disk), read_only=True) as fs:
        contents = fs.readbytes("C612ConfigTest.log")
    (out / "C612ConfigTest.log").write_bytes(contents)
    text = contents.decode("ascii", errors="replace")
    print(f"\n=== {mode} ===")
    print("\n".join(line for line in text.splitlines() if line.startswith(("BOARD ", "SUMMARY ", "FAIL ", "END "))))

    assert "END C612CONFIG status=OK" in text, f"{mode} failed!"
    assert "FAIL " not in text, f"{mode} had FAIL check!"
    assert "failed=0" in text, f"{mode} reported non-zero failures!"
    assert f"BOARD {args.board}" in text
    for marker in ("cross_board_smbios_denied", "cross_board_guid_denied",
                   "cross_board_crc_payload_denied", "package_one", "package_two",
                   "next_boot_native_write_locked", "peer_boot_log_protocol_ignored",
                   "boot_log_protocol_roundtrip", "boot_log_wrong_board_payload_denied"):
        assert f"PASS {marker}" in text
    if mode == "real":
        assert "PASS real_store_commit_write_protected" in text
        assert "PASS real_modconfig_save_write_protected" in text
    else:
        for marker in ("peer_boot_log_variable_ignored", "boot_log_volatile_roundtrip",
                       "next_boot_crc_roundtrip", "peer_next_boot_variable_ignored",
                       "next_boot_wrong_board_payload_denied", "next_boot_bad_crc_denied"):
            assert f"PASS {marker}" in text
        assert "PASS store_commit_and_readback_ok" in text
        assert "PASS store_rollback_nvram_ok" in text
        assert "PASS wd_boot3_triggers_safemode_skips_oc" in text
        assert "PASS modconfig_corrupt_nvram_recovers_safe_defaults" in text

    print(f"{mode} PASS sha256={hashlib.sha256(exe.read_bytes()).hexdigest()}")


for m in modes:
    run_mode(m)
