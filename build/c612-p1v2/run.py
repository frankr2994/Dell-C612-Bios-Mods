"""Exercise real and synthetic V4TurboProbe applications on removable FAT32 under Q35."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import time
from uuid import UUID

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "toolchain/python"))
from pyfatfs.PyFat import PyFat
from pyfatfs.PyFatFS import PyFatFS

qemu = Path(os.environ["ProgramFiles"]) / "qemu"
code = qemu / "share/edk2-x86_64-code.fd"
header = bytes.fromhex(
    "00" * 16 + "8d2bf1ff96768b4ca9852747075b4f50"
    "00400800000000005f465648360c0400480078ab0000000284000000001000000000000000000000"
    "782cf3aa7b949a43a1802e144ec37792b8ff03005afe000000000000"
)
ftw = bytes.fromhex("2b29589e687c7d49a0ce6500fd9f1b952caf2c64feffffffe00f000000000000")
assert 4194304 - code.stat().st_size == 0x84000 and len(header) == 100

OLD_LOG = b"Preserve previous capture\r\n"


def variable_store(board, malformed):
    """Seed synthetic EFI variables in guest pflash without a variable writer in the probe."""
    setup = bytearray(0x4EC if board == "ud4p" else 0x3F1)
    intel = bytearray(0x17CD if board == "ud4p" else 0x165E)
    if board == "ud4p":
        setup[0x54] = 2
        setup[0xFB], setup[0xAB], setup[0xAC], setup[0xAE] = 1, 0, 2, 1
        intel[0x6C:0x6F] = bytes((3, 0, 1))
        struct.pack_into("<HHH", setup, 0x55, 36, 36, 35)
        struct.pack_into("<I", setup, 0x42, 12500)
        intel[0x1301] = 1
    else:
        setup[0x179] = 1
        intel[0x1271] = 1
        intel[0x119B] = 2
        struct.pack_into("<H", intel, 0x1578, 31)
    if malformed:
        intel.pop()
    store = bytearray(header)
    setup_guid = "EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9"
    for name, guid, payload in (
        ("Setup", setup_guid, setup),
        ("IntelSetup", setup_guid, intel),
        ("ProcMitAttrib", setup_guid, bytes(7) + b"\x01" + bytes(8)),
        ("PREBOOT CLOCK DATA", "35C6CCB8-E380-41EF-5BA7-92850D9A5A0A",
         struct.pack("<6I", 10000, 0, 0, 0, 12500, 0)),
        ("IccData", "64192DCA-D034-49D2-A6DE-65A829EB4C74", bytes(9) + b"\x01" + bytes(20)),
    ):
        encoded = (name + "\0").encode("utf-16le")
        store.extend(struct.pack("<HBBIQ16xIII16s", 0x55AA, 0x3F, 0, 7, 0, 0,
                                 len(encoded), len(payload), UUID(guid).bytes_le))
        store.extend(encoded)
        store.extend(payload)
        store.extend(b"\xff" * (-len(store) % 4))
    return (store.ljust(0x41000, b"\xff") + ftw).ljust(0x84000, b"\xff")


def check_slots(log):
    """The fixture contains indexed data unrelated to the active-count rows."""
    assert "SLOTS_HOB flags=1A branch=03 marker=01 slots=24 nonzero_working=1" in log
    assert "SLOTS_PROVIDER unavailable=short_mapping" in log
    assert "SLOTS_COMPARE unavailable=missing_copy hob_valid=1 provider_valid=0" in log
    assert "SLOTS_PROVIDER flags=1A branch=03 marker=00 slots=24 nonzero_working=2" in log
    assert "SLOTS_COMPARE flags_diff=0 branch_diff=0 marker_diff=1 response_diffs=1 working_diffs=2" in log
    for source in ("HOB", "PROVIDER"):
        rows = [line for line in log.splitlines() if line.startswith(f"SLOT_{source} ")]
        assert len(rows) == 24
        for i, line in enumerate(rows):
            response = 36 if i == 0 else 30 if i == 23 and source == "HOB" else 0
            values = {15: 31} if source == "HOB" else {15: 32, 23: 0x1234001F}
            working = values.get(i, 0)
            assert line == (f"SLOT_{source} index={i} response_raw={response:08X} "
                            f"working_raw={working:08X} working_low={working & 255}"), line


def boot(board, mode):
    fixture = mode in ("fixture", "bad-size", "pcu")
    sockets = 2 if board == "t7810" else 1
    cores, threads = (16, 2) if mode in ("full", "pcu") else (2, 1)
    cpus = sockets * cores * threads
    exe = HERE / "bin" / board / "EFI/BOOT/BOOTX64.EFI"
    if fixture:
        exe = HERE / "runs" / board / "V4Fixture.efi"
    else:
        assert exe.read_bytes() == (HERE / "bin" / board / "V4TurboProbe.efi").read_bytes()
    out = HERE / "runs" / board / mode
    out.mkdir(parents=True, exist_ok=True)
    disk = out / "probe.img"
    (out / "vars.fd").write_bytes(variable_store(board, mode == "bad-size"))
    with disk.open("wb") as stream:
        stream.truncate(64 << 20)
    fat = PyFat()
    fat.mkfs(str(disk), 32, label="V4PROBE", volume_id=612)
    fat.close()
    with PyFatFS(str(disk)) as fs:
        fs.makedirs("EFI/BOOT")
        fs.writebytes("EFI/BOOT/BOOTX64.EFI", exe.read_bytes())
        fs.writebytes("V4P-000.TXT", OLD_LOG)

    marker = f"END V4TURBOPROBE board={board} fixture={int(fixture)}"
    command = [
        str(qemu / "qemu-system-x86_64.exe"),
        "-machine", "q35,accel=tcg", "-cpu", "qemu64",
        "-smp", f"{cpus},sockets={sockets},cores={cores},threads={threads}",
        "-m", "512", "-net", "none", "-display", "none", "-monitor", "stdio",
        "-debugcon", "file:debug.txt", "-global", "isa-debugcon.iobase=0x402",
        "-serial", "file:serial.txt",
        "-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={code}",
        "-drive", "if=pflash,format=raw,unit=1,file=vars.fd",
        "-drive", "if=none,id=boot,format=raw,file=probe.img",
        "-device", "qemu-xhci,id=xhci",
        "-device", "usb-storage,drive=boot,bus=xhci.0,removable=on,bootindex=1",
    ]
    with (out / "qemu.txt").open("wb") as stream:
        proc = subprocess.Popen(command, cwd=out, stdin=subprocess.PIPE, stdout=stream, stderr=stream)
        try:
            for _ in range(180 if mode in ("full", "pcu") else 80):
                time.sleep(0.5)
                if proc.poll() is not None:
                    raise RuntimeError(f"QEMU terminated. See {out / 'qemu.txt'}")
                with disk.open("rb") as image:
                    if marker.encode() in image.read(8 << 20):
                        time.sleep(0.5)
                        break
            proc.stdin.write(b"quit\n")
            proc.stdin.flush()
            proc.wait(timeout=10)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()

    with PyFatFS(str(disk), read_only=True) as fs:
        assert fs.readbytes("V4P-000.TXT") == OLD_LOG
        report = fs.readbytes("V4P-001.TXT")
    (out / "V4P-001.TXT").write_bytes(report)
    log = report.decode("ascii")
    version = "1.3" if board == "ud4p" else "1"
    assert log.startswith(f"V4TURBOPROBE version={version} board={board} fixture={int(fixture)} file=V4P-001.TXT")
    if not fixture or board != "ud4p":
        assert "SLOTS_" not in log and "SLOT_" not in log
    assert b"ASSERT" not in (out / "debug.txt").read_bytes()
    assert log.rstrip().endswith(marker)
    assert "virtual=1 tcg=1" in log and "GATE native=0" in log
    assert "Platform-specific IO skipped" in log
    assert f"enabled={cpus} sampled={cpus} guarded={cpus}" in log
    assert log.count("TCG guarded_fault_recovered=1") == cpus
    topology = re.findall(r"^CPU index=\d+ bsp=\d package=(\d+) core=(\d+) thread=(\d+)", log, re.M)
    assert len(set(topology)) == cpus
    assert len({(socket, core) for socket, core, thread in topology}) == sockets * cores
    for reg in ("08B", "0CE", "194", "198", "199", "1AC", "1AD", "1AE", "1AF",
                "610", "61E", "690", "0E7", "0E8"):
        assert len(re.findall(rf"^  MSR {reg} ", log, re.M | re.I)) == cpus, reg
    if fixture:
        assert log.count("table=override") == sockets
        assert log.count("BIN count=16 ratio=31") == sockets and "BIN count=17" not in log
        assert log.count("GEAR_CANDIDATE valid=0 fault=GP") == cpus
        assert log.count("FLEX ratio=0 enable=0 bins=0 lock=0") == cpus
        assert log.count("multicore=1 below_ncore=0 limited=0 multicore_log=1") == cpus
        assert "HOB_ROW count=3 cap_offset=00AC" in log
        assert "source=34 work_offset=0E64 work_flags=00000000 working=35" in log
        assert "source=31 work_offset=0F9C" in log
        assert f"HOB_COMPARE rows={16 if sockets == 1 else 0} differences=0" in log
        assert "ramp_bit11=1" in log
        for reason in ("duplicate", "truncated", "zero_length"):
            assert f"FIXTURE HOB {reason}_rejected=1" in log
        assert "invalid_pm_ticks=0" in log
        assert "busy_ratio_x1000=20000" in log
        assert "aperf_over_fixed_Hz=99999860" in log
        if board == "ud4p":
            check_slots(log)
            assert "OC_HOB ce28_copy=1 bin_increment=0 flag_6368=2 flag_636A=0 voltage_mask=00000011" in log
            assert "cmd02_slots=00000024,0000001C,00000019,00000013" in log
            assert "PATH_PROVIDER unavailable=short_mapping" in log
            assert "OC_PROVIDER ce28_copy=0 bin_increment=3" in log
            assert "GEAR_HOB cap=0 gear=10000 gear_ref=10000 gear_scale=0 host=12500 host_ref=10000" in log
            assert "GEAR_PROVIDER cap=1 gear=12500" in log
            assert "FIXTURE PCU valid_ratio=32000" in log
            assert "FIXTURE PCU reject_missing_limit=1" in log and "FIXTURE PCU reject_partial_load=1" in log
            assert "IDLE_HOB record_A_19D=01" in log
            assert "RATIO_HOB raw_6368=02 raw_6386=03 raw_63E4=00000004 raw_64C4=00000005" in log
            assert "IDLE_PROVIDER unavailable=short_mapping" in log
            assert log.count("IDLE_PROVIDER record_A_19D=06") == 1
            assert "ICC usage=0 mask=00000002 status=00000000" in log
            assert "ICC clock=0 range_status=0000001D" in log
            assert "ICC clock=1 current Hz=100000000 divider=0 ratio=5:5" in log
            assert "ICC clock=1 boot Hz=125040000 divider=1 ratio=5:4" in log
            assert "ICC clock=1 default Hz=100000000 divider=0 ratio=5:5" in log
    if mode == "pcu":
        assert "PCU_LOAD cores=16 fixture=1" in log
        assert log.count("PCU_POINT core=") == 64
        assert log.count("valid_mask=7FF") == 64
        assert log.count("min_x1000=31000 max_x1000=31000") == 3
    else:
        assert "PCU_POINT core=" not in log
    if mode not in ("fixture", "pcu"):
        assert "POLICY skipped" in log and "RATIO count=" not in log
        assert "IDLE_SETUP" not in log
        if mode == "bad-size":
            assert re.search(r"VAR IntelSetup .* valid=0", log)
    elif board == "ud4p":
        assert "IDLE_SETUP xmp_FB=1 c3_AB=0 c6_AC=2 eist_AE=1" in log
        assert "CSTATE package_limit=3 C3_report=0 C6_report=1" in log
        assert "Setup[0059]=0023" in log and "divider=1 " in log
        assert "HostClk=10000 GearRatio=12500" in log
        assert "ICC saved_divider=1" in log
        assert "MIT bclk_visible=1 gear_visible=0" in log
    else:
        assert "POLICY A34 dell_turbo=1" in log
        assert "IntelSetup[1578]=001F" in log and "divider=2 " in log
        assert "ProcMitAttrib" not in log
    print(f"{board} {mode} PASS CPUs={cpus} bytes={len(report)} sha256={hashlib.sha256(exe.read_bytes()).hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--board", choices=["ud4p", "t5810", "t7810"], required=True)
    parser.add_argument("--mode", choices=["real", "fixture", "bad-size", "full", "pcu", "all"], default="all")
    options = parser.parse_args()
    modes = ["real", "fixture", "bad-size"]
    if options.board == "ud4p":
        modes.extend(["full", "pcu"])
    elif options.mode == "pcu":
        parser.error("PCU fixture requires --board ud4p")
    for mode in (modes if options.mode == "all" else [options.mode]):
        boot(options.board, mode)
