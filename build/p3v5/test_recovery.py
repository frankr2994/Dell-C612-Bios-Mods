"""Run three preview boots on one disposable OVMF variable file."""
from pathlib import Path
from run import QemuGuiSession, create_fresh_varstore, create_esp_image

folder = Path("runs/recovery")
disk = folder / "test.img"
nv = folder / "vars.fd"
folder.mkdir(exist_ok=True, parents=True)
create_fresh_varstore(nv)


def boot(n, keys):
    create_esp_image(disk, Path("bin/unlocked/EFI/BOOT/BOOTX64.EFI"))
    session = QemuGuiSession(folder, disk, nv)
    session.start()
    try:
        session.wait_for_log_marker("START T5810GUI")
        for key in keys:
            session.send_key(key, wait_s=0.65 if key in ("c", "t", "k") else 0.4)
        session.wait_for_log_marker("END T5810GUI status=OK", timeout_s=20)
    finally:
        result = session.stop()
    (folder / f"boot{n}.log").write_text(result)
    return result


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Assertions must be enabled")
    # Save a fan minimum of 30. Recall its predecessor, discard, queue a trial at 42.
    first = boot(1, ["7", "down", "ret", "3", "0", "ret", "f10", "c",
                     "f10", "k", "esc", "f5", "ret", "4", "2", "ret", "f10", "t", "esc"])
    assert "SNAPSHOT saved trial=0" in first and "SNAPSHOT staged trial=0 fan=0" in first
    assert "SNAPSHOT saved trial=1" in first
    print("PASS previous settings + scheduled trial", flush=True)
    second = boot(2, ["f5", "esc"])
    assert "SNAPSHOT staged trial=1 fan=42" in second
    print("PASS trial staged for one session", flush=True)
    third = boot(3, ["f11", "minus", "ret", "f10", "c", "esc"])
    assert "SNAPSHOT staged trial=1" not in third and "EXTENDED fan=30" in third
    assert "BOOT_MENU verified=1" in third
    print("PASS original fan policy restored + virtual BootOrder and BootNext readback")
