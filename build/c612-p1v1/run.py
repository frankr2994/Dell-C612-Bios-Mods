"""Boot a C612 probe in Q35/OVMF with USB logging and an NVMe endpoint."""
import argparse
import hashlib
import os
import re
import struct
import subprocess
import sys
import time
from pathlib import Path
from uuid import UUID

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "toolchain/python"))
from pyfatfs.PyFat import PyFat
from pyfatfs.PyFatFS import PyFatFS

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--board", required=True, choices=("t5810", "t7810"))
args = parser.parse_args()
qemu = Path(os.environ["ProgramFiles"]) / "qemu"
code = qemu / "share/edk2-x86_64-code.fd"
exe = HERE / "bin" / args.board / "EFI/BOOT/BOOTX64.EFI"
out = HERE / "runs" / args.board
out.mkdir(parents=True, exist_ok=True)
disk = out / "probe.img"

# Match the empty 4 MiB template used by the ConfigLib harness.
header = bytes.fromhex(
    "00" * 16 + "8d2bf1ff96768b4ca9852747075b4f50"
    "00400800000000005f465648360c0400480078ab0000000284000000001000000000000000000000"
    "782cf3aa7b949a43a1802e144ec37792b8ff03005afe000000000000"
)
ftw = bytes.fromhex("2b29589e687c7d49a0ce6500fd9f1b952caf2c64feffffffe00f000000000000")
assert 4194304 - code.stat().st_size == 0x84000 and len(header) == 100
# Synthetic records in the private OVMF authenticated-format store. The probe
# performs no EFI variable writes to create them.
store = bytearray(header)
setup_guid = UUID("EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9")
slots_guid = UUID("E380280C-4C35-4AA3-B961-7AE489A2B926")
for name, guid, attributes, payload in (
    ("Setup", setup_guid, 7, bytes(0x3F1)),
    ("IntelSetup", setup_guid, 7, bytes(0x165E)),
    ("BifurcationData", setup_guid, 3, bytes((2,)) + bytes(0xA29)),
    ("SLOTS DATA", slots_guid, 7, bytes((3,) * 6 + (1, 2, 3, 4, 5, 6))),
):
    encoded = (name + "\0").encode("utf-16le")
    store.extend(struct.pack("<HBBIQ16xIII16s", 0x55AA, 0x3F, 0, attributes, 0, 0,
                             len(encoded), len(payload), guid.bytes_le))
    store.extend(encoded)
    store.extend(payload)
    store.extend(b"\xff" * (-len(store) % 4))
(out / "vars.fd").write_bytes((store.ljust(0x41000, b"\xff") + ftw).ljust(0x84000, b"\xff"))
(out / "type9.bin").write_bytes(bytes.fromhex("09111f0901b10b030401000c0100000100") + b"Fixture Slot\0\0")
with disk.open("wb") as stream:
    stream.truncate(64 << 20)
with (out / "nvme.img").open("wb") as stream:
    stream.truncate(8 << 20)
fat = PyFat()
fat.mkfs(str(disk), 32, label="C612PROBE", volume_id=612)
fat.close()
with PyFatFS(str(disk)) as fs:
    fs.makedirs("EFI/BOOT")
    fs.writebytes("EFI/BOOT/BOOTX64.EFI", exe.read_bytes())

sockets = 2 if args.board == "t7810" else 1
expected = f"END C612PROBE board={args.board} log_failed=0"
command = [
    str(qemu / "qemu-system-x86_64.exe"),
    "-machine", "q35,accel=tcg", "-cpu", "qemu64",
    "-smp", f"{2 * sockets},sockets={sockets},cores=2,threads=1",
    "-smbios", "file=type9.bin",
    "-m", "512", "-net", "none", "-display", "none", "-monitor", "stdio",
    "-debugcon", "file:debug.txt", "-global", "isa-debugcon.iobase=0x402",
    "-serial", "file:serial.txt",
    "-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={code}",
    "-drive", "if=pflash,format=raw,unit=1,file=vars.fd",
    "-drive", "if=none,id=boot,format=raw,file=probe.img",
    "-device", "qemu-xhci,id=xhci",
    "-device", "usb-storage,drive=boot,bus=xhci.0,removable=on,bootindex=2",
    "-device", "pcie-root-port,id=rp0,slot=4",
    "-drive", "if=none,id=nvm,format=raw,file=nvme.img",
    "-device", "nvme,drive=nvm,bus=rp0,serial=C612-OVMF,bootindex=1",
]

with (out / "qemu.txt").open("wb") as stream:
    proc = subprocess.Popen(command, cwd=out, stdin=subprocess.PIPE, stdout=stream, stderr=stream)
    try:
        for _ in range(90):
            time.sleep(1)
            if proc.poll() is not None:
                raise RuntimeError(f"QEMU terminated. See {out / 'qemu.txt'}")
            with disk.open("rb") as image:
                image.seek(0)
                # The marker is in the small USB log near the start of the FAT volume.
                if expected.encode() in image.read(8 << 20):
                    break
        proc.stdin.write(b"quit\n")
        proc.stdin.flush()
        proc.wait(timeout=10)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()

with PyFatFS(str(disk), read_only=True) as fs:
    report = fs.readbytes("C612Probe.log")
(out / "C612Probe.log").write_bytes(report)
log = report.decode("ascii", errors="replace")
debug = (out / "debug.txt").read_bytes()
assert b"ASSERT" not in debug
assert expected in log
assert "identity native=0 virtual=1 tcg=1" in log
assert f"enabled={2 * sockets} sampled={2 * sockets} packages={sockets}" in log
assert len(re.findall(r"^  CPUID=.*guard=1", log, re.M)) == 2 * sockets
assert len(re.findall(r"^  MSR 13a valid=", log, re.M | re.I)) == 2 * sockets
assert log.count("QEMU guarded fault recovered=1") == 2 * sockets
assert "SPI/uncore skipped: native C612 gate" in log
assert "EC skipped:" in log
assert f"EC profile temperature={9 if sockets == 1 else 10} fan={5 if sockets == 1 else 6}" in log
assert "BRIDGE primary=" in log and "NVMe BY_DRIVER owner=EDK2" in log
for name, size, attributes in (("Setup", "3F1", "07"), ("IntelSetup", "165E", "07"),
                               ("BifurcationData", "A2A", "03"), ("SLOTS DATA", "C", "07")):
    assert re.search(rf"^VAR {name} guid=\S+ size=0x{size} attributes=0x000000{attributes}", log, re.M | re.I)
assert "SLOTS DATA slot=6 usage=3 downstream=06" in log
assert "label=Fixture Slot" in log and "Type9 raw segment=0000 downstream=01 devfn=00" in log
for line in log.splitlines():
    if line.startswith(("C612PROBE", "MP ", "PACKAGE ", "EC profile ", "END ", "  NVMe BY_DRIVER")):
        print(line)
print(f"{args.board} PASS sha256={hashlib.sha256(exe.read_bytes()).hexdigest()}")
