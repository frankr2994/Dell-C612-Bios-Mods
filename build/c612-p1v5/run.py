"""Boot both EFI builds on disposable Q35/TCG removable drives. No host disk passthrough."""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import subprocess
import re
import sys
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "c612-p1v2"))
from run import PyFat, PyFatFS, code, qemu, variable_store, OLD_LOG


def boot(variant):
    fixture = variant != "production"
    exe = HERE / ("runs/Fixture.efi" if fixture else "bin/ud4p/EFI/BOOT/BOOTX64.EFI")
    if not fixture:
        assert exe.read_bytes() == (HERE / "bin/ud4p/V4TurboTest.efi").read_bytes()
    keys = {"confirm": ["shift-t", "shift-e", "shift-s", "shift-t"],
            "cancel": ["ret"], "timeout": [], "partial": ["shift-t", "shift-e", "s"]}.get(variant)
    prompted = False
    out = HERE / "runs" / variant
    out.mkdir(parents=True, exist_ok=True)
    disk = out / "test.img"
    (out / "vars.fd").write_bytes(variable_store("ud4p", False))
    with disk.open("wb") as stream:
        stream.truncate(64 << 20)
    fat = PyFat()
    fat.mkfs(str(disk), 32, label="TURBOTEST", volume_id=99)
    fat.close()
    with PyFatFS(str(disk)) as fs:
        fs.makedirs("EFI/BOOT")
        fs.writebytes("EFI/BOOT/BOOTX64.EFI", exe.read_bytes())
        fs.writebytes("V4T-000.TXT", OLD_LOG)

    args = [
        str(qemu / "qemu-system-x86_64.exe"),
        "-machine", "q35,accel=tcg", "-cpu", "qemu64", "-smp", "2",
        "-m", "512", "-net", "none", "-display", "none", "-monitor", "stdio",
        "-debugcon", "file:debug.txt", "-global", "isa-debugcon.iobase=0x402",
        "-serial", "file:serial.txt", "-no-reboot",
        "-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={code}",
        "-drive", "if=pflash,format=raw,unit=1,file=vars.fd",
        "-drive", "if=none,id=boot,format=raw,file=test.img",
        "-device", "qemu-xhci,id=xhci",
        "-device", "usb-storage,drive=boot,bus=xhci.0,removable=on,bootindex=1",
    ]
    with (out / "qemu.txt").open("wb") as stream:
        proc = subprocess.Popen(args, cwd=out, stdin=subprocess.PIPE, stdout=stream, stderr=stream)
        try:
            for _ in range(300):
                time.sleep(.5)
                if proc.poll() is not None:
                    raise RuntimeError(f"QEMU stopped, see {out}")
                serial = out / "serial.txt"
                if fixture and not prompted and serial.exists() and b"No Enter needed." in serial.read_bytes():
                    prompted = True
                    for key in keys:
                        proc.stdin.write(f"sendkey {key} 80\n".encode())
                        proc.stdin.flush()
                        time.sleep(.25)
                with disk.open("rb") as f:
                    # Require CRLF, since the EFI itself contains the format string.
                    if b"\r\nEND V4TURBOTEST status=" in f.read(8 << 20):
                        time.sleep(.5)
                        break
            proc.stdin.write(b"quit\n")
            proc.stdin.flush()
            proc.wait(timeout=10)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()

    with PyFatFS(str(disk), read_only=True) as fs:
        assert fs.readbytes("V4T-000.TXT") == OLD_LOG
        report = fs.readbytes("V4T-001.TXT")
    (out / "V4T-001.TXT").write_bytes(report)
    log = report.decode("ascii")
    print(variant, log.splitlines()[-2:], flush=True)
    assert b"ASSERT" not in (out / "debug.txt").read_bytes()
    assert f"version=1.5 fixture={int(fixture)} file=V4T-001.TXT" in log
    if fixture:
        assert prompted and f"INPUT confirmed={int(variant == 'confirm')}" in log
        assert "GUARD recovered=1" in log and "busy_ratio_x1000=31000" in log
        assert log.count("pass=1") == 28 and "pass=0" not in log
        traces = log.split("TIMING ticks_per_us=2600 ")[1:]
        assert len(traces) == 7
        schedule = [0, 1, 5, 10, 25, 50, 100] + list(range(250, 1000001, 250))
        for trace, clear, smi in zip(traces, (4, 4006, 1, 131, 131, 131, 346),
                                     ((0, 0), (0, 0), (0, 0), (1, 1), None, (1, 0), (1, 1))):
            points = re.findall(r"TRACE target_us=(\d+) begin_ticks=(\d+) end_ticks=(\d+) valid=1 1AC=([\dA-F]+)", trace)
            assert [int(p[0]) for p in points] == schedule
            assert "samples=4007 windows=50" in trace
            assert "SCHEDULE duration_us=1000000 interval_us=250 targets=4007 window_us=20000" in trace
            if smi is None:
                assert "SMI_TRANSITION valid=0" in trace and "SMI_TRACE valid=0" in trace
            else:
                assert f"SMI_TRANSITION valid=1 outer_delta={smi[0]} inner_delta={smi[1]}" in trace
                assert f"SMI_TRACE valid=1 delta={smi[0]}" in trace
            prior = 0
            starts, delays = [], []
            for i, (us, start, end, value) in enumerate(points):
                assert prior <= int(start) <= int(end) and int(start) >= int(us) * 2600
                prior = int(end)
                starts.append(int(start))
                delays.append(int(start) - int(us) * 2600)
                assert int(value, 16) == (1 << 63 if i < clear else 0)
            assert starts[-1] >= 2600000000
            gap = max(b-a for a,b in zip(starts, starts[1:]))
            late = sum(d >= 650000 for d in delays)
            assert f"CADENCE max_gap_ticks={gap} max_late_ticks={max(delays)} late_by_250us_or_more={late}" in trace
            assert f"last_set_index={clear-1} first_clear_index={clear}" in trace
        assert log.rstrip().endswith("END V4TURBOTEST status=Success")
    else:
        assert "MODE usb" in log and "STOP identity" in log
        assert "CONFIRMED" not in log and "RESULT" not in log
        assert log.rstrip().endswith("END V4TURBOTEST status=Unsupported")


if __name__ == "__main__":
    # Separate work directories and disposable disks for each VM.
    with ThreadPoolExecutor(max_workers=5) as pool:
        list(pool.map(boot, ("production", "confirm", "cancel", "partial", "timeout")))
    print("All QEMU checks passed.")
