"""Automated QEMU/OVMF visual & functional verification suite (and interactive launcher) for T5810Gui.efi."""
import argparse
import hashlib
import os
import subprocess
import sys
import time
from pathlib import Path
from PIL import Image

if not __debug__:
    raise RuntimeError("OVMF checks require Python assertions")

here = Path(__file__).resolve().parent
os.chdir(here)
sys.path.insert(0, str(here.parents[1] / "toolchain/python"))
from pyfatfs.PyFat import PyFat
from pyfatfs.PyFatFS import PyFatFS

QEMU_DIR = Path(os.environ["ProgramFiles"]) / "qemu"
OVMF_CODE = QEMU_DIR / "share/edk2-x86_64-code.fd"

# Empty 4 MiB OVMF varstore template (matches build/p1v2/run.py and build/p2v1/run.py).
HEADER = bytes.fromhex(
    "00" * 16 + "8d2bf1ff96768b4ca9852747075b4f50"
    "00400800000000005f465648360c0400480078ab0000000284000000001000000000000000000000"
    "782cf3aa7b949a43a1802e144ec37792b8ff03005afe000000000000"
)
FTW = bytes.fromhex("2b29589e687c7d49a0ce6500fd9f1b952caf2c64feffffffe00f000000000000")
assert 4194304 - OVMF_CODE.stat().st_size == 0x84000 and len(HEADER) == 100


def create_fresh_varstore(path: Path) -> None:
    path.write_bytes((HEADER.ljust(0x41000, b"\xff") + FTW).ljust(0x84000, b"\xff"))


def create_esp_image(disk: Path, efi_path: Path, extra_files: dict[str, bytes] | None = None) -> None:
    with disk.open("wb") as f:
        f.truncate(64 << 20)
    p = PyFat()
    p.mkfs(str(disk), 32, label="T5810GUI", volume_id=58103)
    p.close()
    with PyFatFS(str(disk)) as fs:
        fs.makedirs("EFI/BOOT")
        fs.writebytes("EFI/BOOT/BOOTX64.EFI", efi_path.read_bytes())
        if extra_files:
            for rel, data in extra_files.items():
                fs.writebytes(rel, data)


def read_esp_log(disk: Path) -> str:
    try:
        with PyFatFS(str(disk), read_only=True) as fs:
            if fs.exists("T5810Gui.log"):
                return fs.readbytes("T5810Gui.log").decode("ascii", errors="replace")
    except Exception:
        pass
    return ""


def convert_ppm_to_png(ppm: Path, png: Path) -> tuple[int, int, int]:
    img = Image.open(ppm)
    w, h = img.size
    colors = len(img.getcolors(maxcolors=65536) or [1, 2, 3])
    img.save(png, format="PNG")
    try:
        ppm.unlink()
    except OSError:
        pass
    return w, h, colors


def run_interactive(mode: str, fresh: bool = False) -> None:
    assert mode in ["real", "v4", "v3", "unlocked", "active"]
    out = Path("runs") / f"interactive-{mode}"
    out.mkdir(parents=True, exist_ok=True)
    exe = Path("bin") / mode / "EFI/BOOT/BOOTX64.EFI"
    assert exe.exists(), f"Missing binary {exe}; run compile.py first."

    disk = out / "test.img"
    nv = out / "vars.fd"
    if fresh or not nv.exists():
        create_fresh_varstore(nv)
    create_esp_image(disk, exe)

    cmd = [
        str(QEMU_DIR / "qemu-system-x86_64.exe"),
        "-machine", "q35,accel=tcg",
        "-cpu", "qemu64",
        "-vga", "std",
        "-m", "512",
        "-net", "none",
        "-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={OVMF_CODE}",
        "-drive", "if=pflash,format=raw,unit=1,file=vars.fd",
        "-drive", "if=none,id=boot,format=raw,file=test.img",
        "-device", "qemu-xhci",
        "-device", "usb-kbd",
        "-device", "usb-mouse",
        "-device", "usb-storage,drive=boot,bootindex=1",
    ]
    print(f"Launching interactive QEMU ({mode}) — close QEMU window or press ESC in GUI to exit.")
    subprocess.run(cmd, cwd=out, check=False)


class QemuGuiSession:
    def __init__(self, out: Path, disk: Path, nv: Path):
        self.out = out
        self.disk = disk
        self.nv = nv
        self.proc = None
        self.log_fh = None

    def start(self) -> None:
        cmd = [
            str(QEMU_DIR / "qemu-system-x86_64.exe"),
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
            "-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={OVMF_CODE}",
            "-drive", "if=pflash,format=raw,unit=1,file=vars.fd",
            "-drive", "if=none,id=boot,format=raw,file=test.img",
            "-device", "qemu-xhci",
            "-device", "usb-kbd",
            "-device", "usb-mouse",
            "-device", "usb-storage,drive=boot,bootindex=1",
        ]
        self.log_fh = open(self.out / "qemu.txt", "wb")
        self.proc = subprocess.Popen(
            cmd, cwd=self.out, stdin=subprocess.PIPE, stdout=self.log_fh, stderr=self.log_fh
        )

    def wait_for_log_marker(self, marker: str, timeout_s: int = 90) -> None:
        for _ in range(timeout_s * 2):
            time.sleep(0.5)
            if self.proc.poll() is not None:
                raise RuntimeError((self.out / "qemu.txt").read_text(errors="ignore")[-600:])
            if marker in read_esp_log(self.disk):
                time.sleep(0.7)  # Allow GOP Blt to finish presenting frame
                return
        raise TimeoutError(f"Timed out waiting for log marker {marker!r} in {self.out}")

    def send_cmd(self, cmd: str, wait_s: float = 0.6) -> None:
        assert self.proc is not None and self.proc.stdin is not None
        self.proc.stdin.write((cmd + "\n").encode("ascii"))
        self.proc.stdin.flush()
        time.sleep(wait_s)

    def send_key(self, key: str, wait_s: float = 0.7) -> None:
        self.send_cmd(f"sendkey {key}", wait_s=wait_s)

    def screendump(self, png_name: str) -> tuple[Path, tuple[int, int, int]]:
        ppm = self.out / (png_name + ".ppm")
        png = self.out / png_name
        if ppm.exists():
            ppm.unlink()
        self.send_cmd(f"screendump {ppm.name}", wait_s=0.6)
        for _ in range(20):
            if ppm.exists() and ppm.stat().st_size > 1000:
                break
            time.sleep(0.25)
        assert ppm.exists() and ppm.stat().st_size > 1000, f"screendump missing: {ppm}"
        info = convert_ppm_to_png(ppm, png)
        assert info[0] >= 800 and info[1] >= 600, f"Unexpected resolution {info} for {png}"
        assert info[2] >= 5, f"Blank/flat frame ({info[2]} colors) for {png}"
        return png, info

    def stop(self) -> str:
        if self.proc is not None:
            try:
                if self.proc.poll() is None:
                    self.send_cmd("quit", wait_s=0.2)
                    self.proc.wait(timeout=10)
            finally:
                if self.proc.poll() is None:
                    self.proc.kill()
                    self.proc.wait()
        if self.log_fh is not None:
            self.log_fh.close()
        assert b"ASSERT " not in (self.out / "debug.txt").read_bytes(), f"OVMF ASSERT in {self.out}"
        log_txt = read_esp_log(self.disk)
        (self.out / "T5810Gui.log").write_text(log_txt, encoding="utf-8")
        return log_txt


def verify_mode(mode: str) -> tuple[int, list[Path]]:
    assert mode in ["real", "v4", "v3", "unlocked", "active"]
    out = Path("runs") / mode
    out.mkdir(parents=True, exist_ok=True)
    exe = Path("bin") / mode / "EFI/BOOT/BOOTX64.EFI"
    assert exe.exists(), f"Missing {exe}"
    disk = out / "test.img"
    nv = out / "vars.fd"

    shots: list[Path] = []
    checks = 0

    def chk(cond: bool, msg: str) -> None:
        nonlocal checks
        if not cond:
            raise AssertionError(f"[{mode}] FAIL: {msg}")
        checks += 1
        print(f"  PASS [{mode}] {msg}", flush=True)

    create_fresh_varstore(nv)
    create_esp_image(disk, exe)

    sess = QemuGuiSession(out, disk, nv)
    sess.start()
    try:
        sess.wait_for_log_marker("START T5810GUI")

        if mode in ("real", "active"):
            if mode == "active":
                chk(exe.read_bytes() == Path("T5810Gui-Active.efi").read_bytes(), "active_payload")
            p, info = sess.screendump("real_dashboard.png")
            shots.append(p)
            chk(info[0] == 1280 and info[1] == 720, f"real_dashboard_gop_1280x720 ({info[0]}x{info[1]})")

            # Switch to OC & Power, move to Turbo Mode (editable in preview), stage an edit in RAM, open F10 and attempt Commit -> must be Write Protected
            sess.send_key("2")
            for _ in range(4):
                sess.send_key("down", wait_s=0.3)
            sess.send_key("ret")
            sess.send_key("f10")
            sess.send_key("c", wait_s=0.9)
            p, _ = sess.screendump("real_f10_write_protected.png")
            shots.append(p)

            # Close modal, view Raw HII / Fallback tab, then exit cleanly
            sess.send_key("esc")
            sess.send_key("6")
            p, _ = sess.screendump("real_raw_hii.png")
            shots.append(p)

            sess.send_key("f10")
            sess.send_key("x", wait_s=1.0)
            sess.wait_for_log_marker("END T5810GUI status=OK", timeout_s=20)
            log = sess.stop()

            chk("canWrite=0" in log, "real_canWrite_is_0")
            chk("COMMIT status=Write Protected" in log, "real_commit_hard_blocked_write_protected")
            chk("END T5810GUI status=OK" in log, "real_clean_exit")

        elif mode == "v4":
            p, info = sess.screendump("v4_dashboard.png")
            shots.append(p)
            chk(info[0] == 1280 and info[1] == 720, f"v4_dashboard_1280x720 ({info[0]}x{info[1]})")

            sess.send_key("2")
            p, _ = sess.screendump("v4_oc_power_gated.png")
            shots.append(p)

            sess.send_key("3")
            p, _ = sess.screendump("v4_memory_mrc_lock.png")
            shots.append(p)

            sess.send_key("5")
            p, _ = sess.screendump("v4_hardware_fans.png")
            shots.append(p)

            sess.send_key("esc", wait_s=1.0)
            sess.wait_for_log_marker("END T5810GUI status=OK", timeout_s=20)
            log = sess.stop()

            chk("arch=locked-v4" in log, "v4_archetype_locked_v4")
            chk("TAB id=1 items=20 hidden=50" in log, "v4_oc_tab_hides_50_unlocked_and_tbu_fields")
            chk("TAB id=2 items=17 hidden=1" in log, "v4_memory_tab_hides_xmp_when_absent")
            chk("END T5810GUI status=OK" in log, "v4_clean_exit")

        elif mode == "v3":
            sess.send_key("2")
            p, _ = sess.screendump("v3_oc_power_tbu.png")
            shots.append(p)

            # Switch to PCIe & Storage tab, move cursor to Setup +0x2A (Above 4G) to display +0x70 UI grayed dependency
            sess.send_key("4")
            sess.send_key("down")
            sess.send_key("down")
            p, _ = sess.screendump("v3_pcie_above4g_dep.png")
            shots.append(p)

            sess.send_key("esc", wait_s=1.0)
            sess.wait_for_log_marker("END T5810GUI status=OK", timeout_s=20)
            log = sess.stop()

            chk("arch=locked-v3" in log, "v3_archetype_locked_v3")
            chk("TAB id=1 items=53 hidden=17" in log, "v3_oc_tab_exposes_33_conditional_tbu_controls")
            chk("END T5810GUI status=OK" in log, "v3_clean_exit")

        elif mode == "unlocked":
            p, info = sess.screendump("unlocked_dashboard.png")
            shots.append(p)
            chk(info[0] == 1280 and info[1] == 720, f"unlocked_dashboard_1280x720 ({info[0]}x{info[1]})")

            for key in ("f9", "right", "esc"):
                sess.send_key(key)
            # OC & Power tab: all 70 controls unlocked/visible
            sess.send_key("2")
            p, _ = sess.screendump("unlocked_oc_power.png")
            shots.append(p)

            # Stage an edit on C75 or OC Feature (row 0 = OverClocking Feature -> toggle, or down to C75)
            sess.send_key("down")  # C75 Overclocking Lock
            sess.send_key("ret")   # Toggle C75 inverted polarity!

            # PCIe & Storage tab: show ReBAR GPU + edit ReBAR Enable
            sess.send_key("4")
            sess.send_key("ret")   # Toggle T5810ModConfig ReBAR Enable
            p, _ = sess.screendump("unlocked_pcie_rebar.png")
            shots.append(p)

            # Open F10 Save & Exit Diff Modal -> capture before commit
            sess.send_key("f10")
            p, _ = sess.screendump("unlocked_f10_diff_modal.png")
            shots.append(p)

            # Commit & Verify to OVMF pflash, then exit
            sess.send_key("c", wait_s=1.0)
            sess.send_key("esc", wait_s=1.0)
            sess.wait_for_log_marker("END T5810GUI status=OK", timeout_s=20)
            log1 = sess.stop()

            chk("DXE edit=0" in log1, "profile_power_edit")
            chk("arch=unlocked-v3" in log1, "unlocked_archetype_unlocked_v3")
            chk("TAB id=1 items=70 hidden=0" in log1, "unlocked_oc_tab_exposes_all_70_controls")
            chk("EDIT fid=1 c75_lock_enabled=1" in log1, "unlocked_c75_inverted_toggle_staged")
            chk("COMMIT status=EFI_SUCCESS verified=1" in log1, "unlocked_f10_commit_and_readback_verified")
            chk("END T5810GUI status=OK" in log1, "unlocked_boot1_clean_exit")

            # --- Boot 2 on the SAME vars.fd pflash: Verify Safe Mode after 2 simulated failures ---
            out_sm = Path("runs") / "unlocked-safemode"
            out_sm.mkdir(parents=True, exist_ok=True)
            nv_sm = out_sm / "vars.fd"
            nv_sm.write_bytes(nv.read_bytes())  # Carry forward committed pflash!
            disk_sm = out_sm / "test.img"
            create_esp_image(disk_sm, exe, extra_files={"SIMFAIL.TXT": b"2fail"})

            sess2 = QemuGuiSession(out_sm, disk_sm, nv_sm)
            sess2.start()
            try:
                sess2.wait_for_log_marker("START T5810GUI")
                p, _ = sess2.screendump("unlocked_safemode_banner.png")
                shots.append(p)

                # Open F9 OC Profiles & Watchdog Modal -> capture Safe Mode active
                sess2.send_key("f9")
                p, _ = sess2.screendump("unlocked_f9_safemode_modal.png")
                shots.append(p)

                # Clear Safe Mode [W] -> capture cleared state
                sess2.send_key("w", wait_s=0.9)
                p, _ = sess2.screendump("unlocked_f9_cleared.png")
                shots.append(p)

                sess2.send_key("esc")
                sess2.send_key("esc", wait_s=1.0)
                sess2.wait_for_log_marker("END T5810GUI status=OK", timeout_s=20)
                log2 = sess2.stop()

                chk("WATCHDOG_SIM apply1=1 apply2=1 apply3=0 safemode=1 attempts=2" in log2, "safemode_2fail_triggers_on_boot3")
                chk("safemode=1" in log2, "safemode_banner_active_at_start")
                chk("WATCHDOG_CLEAR status=Success safemode=0" in log2, "safemode_f9_clear_persisted")
                chk("END T5810GUI status=OK" in log2, "unlocked_safemode_clean_exit")
            except Exception:
                if sess2.proc and sess2.proc.poll() is None:
                    sess2.proc.kill()
                raise
    except Exception:
        if sess.proc and sess.proc.poll() is None:
            sess.proc.kill()
        raise

    print(f"=== {mode} COMPLETE: {checks} checks PASS, {len(shots)} PNGs captured ===", flush=True)
    return checks, shots


def main() -> None:
    ap = argparse.ArgumentParser(description="T5810Gui.efi QEMU/OVMF test & interactive launcher")
    ap.add_argument("--interactive", metavar="MODE", choices=["real", "v4", "v3", "unlocked", "active"],
                    help="Launch interactive QEMU window for manual keyboard/mouse navigation")
    ap.add_argument("--fresh", action="store_true", help="Reset interactive OVMF varstore before launch")
    ap.add_argument("modes", nargs="*", help="Modes to verify automatically (default: real v4 v3 unlocked)")
    args = ap.parse_args()

    if args.interactive:
        run_interactive(args.interactive, fresh=args.fresh)
        return

    modes = args.modes or ["real", "v4", "v3", "unlocked", "active"]
    total_checks = 0
    all_shots: list[Path] = []
    for m in modes:
        c, s = verify_mode(m)
        total_checks += c
        all_shots.extend(s)

    print(f"\nALL MODES PASS: {total_checks} checks, {len(all_shots)} screenshots captured:")
    for s in all_shots:
        print(f"  {s.resolve()}")


if __name__ == "__main__":
    main()
