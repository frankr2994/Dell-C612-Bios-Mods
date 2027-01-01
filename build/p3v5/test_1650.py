"""Exercise the six-core editor and consume its trial in disposable OVMF storage."""
from pathlib import Path
from struct import unpack_from
from run import (QemuGuiSession, create_fresh_varstore, create_esp_image, read_esp_file,
                 validate_modcfg_with_p4v5)

folder = Path("runs/bench-1650")
disk = folder / "test.img"
nv = folder / "vars.fd"


def boot(n, keys, flags=None):
    create_esp_image(disk, Path("bin/1650/EFI/BOOT/BOOTX64.EFI"), flags)
    session = QemuGuiSession(folder, disk, nv)
    session.start()
    try:
        session.wait_for_log_marker("BENCH start", timeout_s=35)
        for item in keys:
            if item.endswith(".png"):
                session.screendump(item)
            else:
                session.send_key(item, wait_s=0.65 if item in ("t", "c", "ret") else 0.32)
        session.wait_for_log_marker("END T5810GUI status=OK", timeout_s=12)
    finally:
        result = session.stop()
        (folder / f"boot{n}.log").write_text(result)
    return result


def main():
    if not __debug__:
        raise SystemExit("Assertions must be enabled")
    folder.mkdir(exist_ok=True, parents=True)
    create_fresh_varstore(nv)
    auto = "BENCH start cores=6 ratios=0,0,0,0,0,0 pending=0 tbu=0"
    request = "cores=6 ratios=41,40,40,40,40,40 pending=1 tbu=0"
    first = boot(1, [
        "home.png", "down", "down", "ret", "up", "right", "esc",  # cancel a 6C edit
        "b", "right", "down", "down", "right", "ret",  # 2C pulls 1C up, 3C..6C stay
        "b", "r", "right", "right", "down", "right", "ratios.png", "ret",
        "2", "down", "spc", "f10", "t", "esc", "spc",  # C75 conflict, then fix
        "f10", "c", "review.png", "t", "esc", "esc",
    ])
    assert auto in first and "arch=unlocked-v3" in first
    assert first.count(auto.replace("start", "open")) == 2
    assert "BENCH invalid table" not in first and first.count("BENCH stage") == 2
    assert "BENCH stage cores=6 ratios=40,40,39,39,39,39 pending=1" in first
    assert "BENCH stage " + request in first
    assert "BENCH trial blocked Enable Turbo Mode" in first
    assert "BENCH persistent save blocked" in first and "COMMIT status=" not in first
    assert first.count("SNAPSHOT saved trial=1") == 1
    print("PASS 2C raises 1C only, cancel, OC lock, save denial and virtual trial", flush=True)
    second = boot(2, ["b", "trial.png", "esc", "f5", "esc"])
    assert "BENCH start " + request in second and "SNAPSHOT staged trial=1" in second
    # Start on the 6C row at 36x, not Sync. 37x should lift only 5C.
    third = boot(3, [
        "b", *(["down"] * 6), "right", "ret",
        "b", "up", *(["right"] * 11), "sixth48.png", "ret", "f10",
        "sixth48-review.png", "esc",
        # Keep 1C at 49x. Lowering 3C to 47x should pull down 4C..6C.
        "b", "down", "right", "down", "down", "minus", "ret",
        # Raising 6C back to 48x must preserve the faster 1C row.
        "b", "up", "equal", "preserve49.png", "ret",
        "b", "r", "ret", "esc",
    ])
    assert auto in third and "SNAPSHOT staged trial=1" not in third
    assert "BENCH invalid table" not in third
    stages = [line.split("ratios=")[1].split()[0] for line in third.splitlines()
              if line.startswith("BENCH stage ")]
    assert stages == ["38,38,37,37,37,37", "48,48,48,48,48,48", "49,48,47,47,47,47",
                      "49,48,48,48,48,48", "0,0,0,0,0,0"], stages
    assert "MODAL open=F10 pending=6" in third and "COMMIT" not in third
    assert auto.replace("start", "stage") in third
    print("PASS 6C to 48x, lower 3C, preserve 49x, trial expiration and reset", flush=True)
    fourth = boot(4, ["b", "right", "ret", "esc", "esc"], {"SIMFAIL.TXT": b"1"})
    assert "BENCH edit blocked Safe Mode" in fourth and "BENCH stage" not in fourth
    print("PASS Safe Mode blocks benchmark edits")
    create_fresh_varstore(nv)
    fifth = boot(5, [
        "down", "ret", *"4000", "ret", "esc",  # field overflow
        "minus", *"1450", "ret", "esc",  # negative override cannot turn positive
        *"1450", "ret", "voltage.png", "esc",
        "b", *(["right"] * 10), "ret", "f10", "combined.png", "t", "esc",
    ])
    assert "VOLTAGE rejected field=8 value=4000" in fifth
    assert "VOLTAGE rejected field=8 value=-1450" in fifth
    assert fifth.count("VOLTAGE staged field=8 value=1450") == 1
    assert "MODAL open=F10 pending=7" in fifth and "SNAPSHOT saved trial=1" in fifth
    sixth = boot(6, ["b", "r", "ret", "f9", "v", "recalled.png", "s", "esc", "esc"])
    assert "BENCH start cores=6 ratios=48,48,48,48,48,48 pending=1 tbu=0" in sixth
    assert "PROFILE_SAVE slot=0 status=Success" in sixth
    cfg = read_esp_file(disk, "MODCFG.BIN")
    assert cfg is not None
    validate_modcfg_with_p4v5(cfg, expected_tbu=0)
    for base in (20, 20 + 52):
        assert unpack_from("<4h2H", cfg, base + 28) == (0, 0, 0, 0, 1450, 0)
    print("PASS 1450 mV input, 48x one-session recall and unmodified profile voltage bytes")


if __name__ == "__main__":
    main()
