"""Boot V4DeepSweep 1.0 production & fixture EFI builds on disposable Q35/TCG removable drives."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "c612-p1v2"))
from run import PyFat, PyFatFS, code, qemu, variable_store, OLD_LOG


def boot(variant):
    fixture = variant != "production"
    exe = HERE / ("runs/Fixture.efi" if fixture else "bin/ud4p/EFI/BOOT/BOOTX64.EFI")
    if not fixture:
        assert exe.read_bytes() == (HERE / "bin/ud4p/V4DeepSweep.efi").read_bytes()
    keys = {
        "confirm_test": ["shift-t", "shift-e", "shift-s", "shift-t"],
        "confirm_full": ["shift-f", "shift-u", "shift-l", "shift-l"],
        "cancel": ["ret"],
        "timeout": [],
        "partial": ["shift-t", "shift-e", "s"],
    }.get(variant)
    prompted = False
    out = HERE / "runs" / variant
    out.mkdir(parents=True, exist_ok=True)
    disk = out / "test.img"
    (out / "vars.fd").write_bytes(variable_store("ud4p", False))
    with disk.open("wb") as stream:
        stream.truncate(64 << 20)
    fat = PyFat()
    fat.mkfs(str(disk), 32, label="DEEPSWEEP", volume_id=108)
    fat.close()
    with PyFatFS(str(disk)) as fs:
        fs.makedirs("EFI/BOOT")
        fs.writebytes("EFI/BOOT/BOOTX64.EFI", exe.read_bytes())
        fs.writebytes("V4D-000.TXT", OLD_LOG)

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
                time.sleep(0.5)
                if proc.poll() is not None:
                    raise RuntimeError(f"QEMU stopped, see {out}")
                serial = out / "serial.txt"
                if fixture and not prompted and serial.exists() and b"No Enter needed." in serial.read_bytes():
                    prompted = True
                    for key in keys:
                        proc.stdin.write(f"sendkey {key} 80\n".encode())
                        proc.stdin.flush()
                        time.sleep(0.25)
                with disk.open("rb") as f:
                    if b"\r\nEND V4DEEPSWEEP status=" in f.read(8 << 20):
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
        assert fs.readbytes("V4D-000.TXT") == OLD_LOG
        report = fs.readbytes("V4D-001.TXT")
    (out / "V4D-001.TXT").write_bytes(report)
    log = report.decode("ascii")
    print(variant, log.splitlines()[-2:], flush=True)
    assert b"ASSERT" not in (out / "debug.txt").read_bytes()
    assert f"V4DEEPSWEEP version=1.0 fixture={int(fixture)} file=V4D-001.TXT" in log
    if fixture:
        expected_level = {"confirm_test": 1, "confirm_full": 2}.get(variant, 0)
        assert prompted and f"INPUT level={expected_level}" in log, f"Expected level {expected_level}, log tail:\n{log[-400:]}"
        assert "GUARD recovered=1" in log
        assert "PEI_HOB found=1" in log and "valid=1" in log
        assert "PEI_VS_DXE 61E_pre=1(0) 61E_post=0(0)" in log
        assert log.count("pass=1") == 24 and "pass=0" not in log
        assert log.rstrip().endswith("END V4DEEPSWEEP status=Success")
    else:
        assert "MODE direct=1 requested=0" in log
        assert "STOP non_grantley_or_guard_failed" in log
        assert "CONFIRMED" not in log
        assert log.rstrip().endswith("END V4DEEPSWEEP status=Unsupported")


if __name__ == "__main__":
    with ThreadPoolExecutor(max_workers=6) as pool:
        list(pool.map(boot, ("production", "confirm_test", "confirm_full", "cancel", "partial", "timeout")))
    print("All V4DeepSweep QEMU checks passed.")
