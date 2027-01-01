"""Automated QEMU/OVMF verification suite for T5810ModInitDxe.efi (Offline storage and regression tests)."""
import hashlib
import importlib.util
import os
import re
import subprocess
import sys
import time
from pathlib import Path

if not __debug__:
    raise RuntimeError("OVMF checks require Python assertions")

here = Path(__file__).resolve().parent
os.chdir(here)
from prepare_nvme import ROOT
sys.path.insert(0, str(ROOT / "toolchain/python"))
if not importlib.util.find_spec("pkg_resources"):
    sys.path.append(str(Path(sys.prefix) / "Lib/site-packages/pip/_vendor"))
from pyfatfs.PyFat import PyFat
from pyfatfs.PyFatFS import PyFatFS

q = Path(os.environ["ProgramFiles"]) / "qemu"
code = q / "share/edk2-x86_64-code.fd"

# Empty 4 MiB OVMF varstore template (matches build/p1v2/run.py..p3v1/run.py).
HEADER = bytes.fromhex(
    "00" * 16 + "8d2bf1ff96768b4ca9852747075b4f50"
    "00400800000000005f465648360c0400480078ab0000000284000000001000000000000000000000"
    "782cf3aa7b949a43a1802e144ec37792b8ff03005afe000000000000"
)
FTW = bytes.fromhex("2b29589e687c7d49a0ce6500fd9f1b952caf2c64feffffffe00f000000000000")
assert 4194304 - code.stat().st_size == 0x84000 and len(HEADER) == 100

HARNESS_EFI = Path("bin/harness/T5810DxeHarness.efi")
STUB_GUI_EFI = Path("bin/harness/T5810StubGui.efi")

# Ordered suite: (scenario_name, dxe_mode, reuse_vars_from_dir_or_None)
SUITES = {
    "nvme": [("nvme-" + case, "real" if case == "native" else "unlocked",
              {"boot2": "nvme-boot1", "boot3": "nvme-boot2"}.get(case))
             for case in ("enabled", "disabled", "crc", "version", "missing", "native",
                          "prior", "latched", "boot1", "boot2", "boot3", "legacy",
                          "csm", "rom", "rollback", "multi", "noreset", "invalid", "production", "ioerror")],
    **{s: [(s, "v3-patched" if s.endswith("patched") else "v3-tbu", None)] for s in ("v3-tbu-on", "v3-tbu-off", "v3-tbu-safemode",
                                           "v3-tbu-corrupt", "v3-tbu-c6", "v3-tbu-patched")},
    "v4-untouched": [("v4-untouched", "v4-tbu", None)],
    "unlocked-untouched": [("unlocked-untouched", "unlocked-tbu", None)],
    "watchdog-denied": [("watchdog-denied", "unlocked", None)],
    "real": [("real", "real", None)],
    "v4": [("v4", "v4", None), ("v4-clamp", "v4", None)],
    "v3": [("v3", "v3", None)],
    "unlocked": [("unlocked", "unlocked", None), ("unlocked-clamp", "unlocked", None)],
    "rebar": [
        ("rebar-locked", "unlocked", None),
        ("rebar-cap4g", "unlocked", None),
        ("rebar-auto", "unlocked", None),
    ],
    "f2-hook": [
        ("f2-gui", "unlocked", None),
        ("f2-fallback", "unlocked", None),
        ("f2-missing-gui", "unlocked", None),
    ],
    "safemode": [
        ("safemode-fail1", "unlocked", None),
        ("safemode-fail2", "unlocked", "safemode-fail1"),
        ("safemode-boot3", "unlocked", "safemode-fail2"),
    ],
}


def nvme_disk(out, index):
    """Disposable protective MBR + mirrored GPT + single FAT32 ESP."""
    import struct
    import uuid
    import zlib

    fat = out / "esp.img"
    with fat.open("wb") as f:
        f.truncate(64 << 20)
    pf = PyFat()
    pf.mkfs(str(fat), 32, label="TESTESP", volume_id=58105 + index)
    pf.close()
    with PyFatFS(str(fat)) as fs:
        fs.makedirs("EFI/BOOT")
        fs.writebytes("EFI/BOOT/BOOTX64.EFI", STUB_GUI_EFI.read_bytes())
    disk = out / f"nv{index}.img"
    last = (68 << 11) - 1
    table = bytearray(128 * 128)
    struct.pack_into("<16s16sQQQ", table, 0, uuid.UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b").bytes_le,
                     uuid.UUID(int=581000+index).bytes_le, 2048, 2047 + (64 << 11), 0)
    with disk.open("wb") as f:
        f.truncate((last+1)*512)
        f.seek(446)
        f.write(struct.pack("<B3sB3sII", 0, b"\0\2\0", 0xee, b"\xff"*3, 1, last))
        f.seek(510)
        f.write(b"\x55\xaa")
        for current, backup, start in [(1, last, 2), (last, 1, last-32)]:
            header = bytearray(struct.pack("<8sIIIIQQQQ16sQIII", b"EFI PART", 0x10000, 92, 0, 0,
                current, backup, 34, last-33, uuid.UUID(int=581010+index).bytes_le,
                start, 128, 128, zlib.crc32(table)))
            struct.pack_into("<I", header, 16, zlib.crc32(header))
            f.seek(current*512)
            f.write(header)
            f.seek(start*512)
            f.write(table)
        f.seek(2048*512)
        f.write(fat.read_bytes())
    return ["-drive", f"if=none,id=n{index},format=raw,file={disk.name}",
            "-device", f"nvme,drive=n{index},serial=TEST000{index}"]


def run_scenario(scenario: str, dxe_mode: str, reuse_vars_from: str | None) -> tuple[int, int]:
    out = Path("runs") / scenario
    out.mkdir(parents=True, exist_ok=True)
    dxe_efi = Path("bin") / dxe_mode / "T5810ModInitDxe.efi"
    assert dxe_efi.exists(), f"Missing {dxe_efi} â€” run compile.py first"
    assert HARNESS_EFI.exists() and STUB_GUI_EFI.exists(), "Missing harness binaries â€” run compile.py first"

    disk = out / "test.img"
    nv = out / "vars.fd"

    if reuse_vars_from is not None:
        src_nv = Path("runs") / reuse_vars_from / "vars.fd"
        assert src_nv.exists(), f"Missing prior pflash {src_nv}"
        nv.write_bytes(src_nv.read_bytes())
    else:
        nv.write_bytes((HEADER.ljust(0x41000, b"\xff") + FTW).ljust(0x84000, b"\xff"))

    with disk.open("wb") as f:
        f.truncate(64 << 20)
    pf = PyFat()
    pf.mkfs(str(disk), 32, label="P4V5TEST", volume_id=58104)
    pf.close()

    with PyFatFS(str(disk)) as fs:
        fs.makedirs("EFI/BOOT")
        fs.writebytes("EFI/BOOT/BOOTX64.EFI", HARNESS_EFI.read_bytes())
        fs.writebytes("T5810ModInitDxe.efi", dxe_efi.read_bytes())
        fs.writebytes("T5810StubGui.efi", STUB_GUI_EFI.read_bytes())
        if dxe_mode.endswith(("-tbu", "-patched")):
            patch = (ROOT / "build/phase0-A34-v01/T5810-A34-System-BIOS.bin").read_bytes()[0x150090:0x158890]
            assert hashlib.sha256(patch).hexdigest() == "aa6edbc04fd826073796e7430ccf460203f07652c003068ea381f97b7df4eece"
            if scenario == "v3-tbu-corrupt":
                patch = patch[:-1] + bytes([patch[-1] ^ 1])
            fs.writebytes("UCODE.BIN", patch)
        if scenario.startswith("nvme-"):
            candidate = Path("T5810NvmExpressDxe.efi")
            if scenario != "nvme-production":
                candidate = Path("bin/harness") / candidate
            fs.writebytes("Candidate.efi", candidate.read_bytes())
        fs.writebytes("SCENARIO.TXT", (scenario + "\n").encode("ascii"))

    command = [
        str(q / "qemu-system-x86_64.exe"),
        "-machine", "q35,accel=tcg",
        "-cpu", "qemu64", "-smp", "4" if dxe_mode.endswith(("-tbu", "-patched")) else "1",
        "-vga", "std",
        "-debugcon", "file:debug.txt",
        "-global", "isa-debugcon.iobase=0x402",
        "-m", "512",
        "-net", "none",
        "-display", "none",
        "-no-reboot",
        "-serial", "file:serial.txt",
        "-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={code}",
        "-drive", "if=pflash,format=raw,unit=1,file=vars.fd",
        "-drive", "if=none,id=boot,format=raw,file=test.img",
        "-device", "qemu-xhci",
        "-device", "usb-storage,drive=boot,bootindex=1",
    ]

    if scenario.startswith("nvme-"):
        for index in range(2 if scenario == "nvme-multi" else 1):
            command.extend(nvme_disk(out, index))
    with open(out / "qemu.txt", "wb") as qlog:
        proc = subprocess.Popen(command, cwd=out, stdout=qlog, stderr=qlog)
        try:
            proc.wait(timeout=60)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            raise RuntimeError(f"QEMU timed out on scenario {scenario}")

    dbg = (out / "debug.txt").read_bytes()
    assert b"ASSERT " not in dbg, f"OVMF ASSERT detected in {scenario}/debug.txt!"

    with PyFatFS(str(disk), read_only=True) as fs:
        entries = fs.listdir("/")
        log_name = next((e for e in entries if e.lower() == "t5810p4.log"), None)
        assert log_name is not None, f"T5810P4.log missing in {scenario}; root={entries}"
        log_bytes = fs.readbytes(log_name)

    (out / "T5810P4.log").write_bytes(log_bytes)
    text = log_bytes.decode("ascii", errors="replace")
    print(f"\n=== {scenario} (dxe={dxe_mode}) ===")
    print(text.strip())

    m = re.search(r"END T5810P4 scenario=(\S+) pass=(\d+) fail=(\d+) status=(\S+)", text)
    assert m is not None and m.group(1) == scenario, f"Missing END marker in {scenario}"
    passed, failed, status = int(m.group(2)), int(m.group(3)), m.group(4)
    assert status == "OK" and failed == 0 and passed > 0, f"Scenario {scenario} failed: pass={passed} fail={failed}"
    assert "FAIL |" not in text, f"Scenario {scenario} contained FAIL line"
    return passed, failed


def main() -> None:
    groups = sys.argv[1:] or list(SUITES)
    total_pass = 0
    total_fail = 0
    total_boots = 0
    t0 = time.time()

    for grp in groups:
        assert grp in SUITES, f"Unknown suite group: {grp}"
        for scen, mode, reuse in SUITES[grp]:
            p, f = run_scenario(scen, mode, reuse)
            total_pass += p
            total_fail += f
            total_boots += 1

    dt = time.time() - t0
    print(
        f"\nSUMMARY: {total_boots} QEMU/OVMF boots, {total_pass}/{total_pass + total_fail} checks PASS, "
        f"0 OVMF ASSERTs ({dt:.1f}s)"
    )


if __name__ == "__main__":
    main()
