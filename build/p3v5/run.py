"""Automated QEMU/OVMF visual & functional verification suite (and interactive launcher) for T5810Gui.efi."""
import argparse
import hashlib
import importlib.util
import io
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
tools = next(root / "toolchain" for root in here.parents if (root / "toolchain/edk2/edksetup.bat").exists())
sys.path.insert(0, str(tools / "python"))
# The local fs dependency imports pkg_resources, removed from recent setuptools.
if not importlib.util.find_spec("pkg_resources"):
    sys.path.append(str(Path(sys.prefix) / "Lib/site-packages/pip/_vendor"))
from pyfatfs.PyFat import PyFat
from pyfatfs.PyFatFS import PyFatFS

QEMU_DIR = Path(os.environ["ProgramFiles"]) / "qemu"
OVMF_CODE = QEMU_DIR / "share/edk2-x86_64-code.fd"

# Empty 4 MiB OVMF varstore template (matches build/p1v2/run.py and build/p2v2/run.py).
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


def read_esp_file(disk: Path, rel: str) -> bytes | None:
    try:
        with PyFatFS(str(disk), read_only=True) as fs:
            if fs.exists(rel):
                return fs.readbytes(rel)
    except Exception:
        pass
    return None


def read_esp_log(disk: Path) -> str:
    raw = read_esp_file(disk, "T5810Gui.log")
    return raw.decode("ascii", errors="replace") if raw is not None else ""


def validate_modcfg_with_p4v5(raw: bytes, expected_tbu: int) -> None:
    import importlib.util
    spec = importlib.util.spec_from_file_location("tbu_profile", here.parents[1] / "build/p4v5/tbu_profile.py")
    assert spec is not None and spec.loader is not None
    tp = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(tp)
    assert len(raw) == tp.SIZE, f"Unexpected T5810ModConfig size {len(raw)} != {tp.SIZE}"
    assert raw[tp.REQUEST] == expected_tbu, f"Expected TbuV3Enabled={expected_tbu}, got {raw[tp.REQUEST]}"
    # Round-trip through p4v5/tbu_profile.py to prove exact v0202 layout & CRC32 compatibility.
    flipped = tp.configure(raw, not bool(expected_tbu))
    assert flipped[tp.REQUEST] == (0 if expected_tbu else 1)
    restored = tp.configure(flipped, bool(expected_tbu))
    assert restored == raw, "T5810ModConfig round-trip mismatch with p4v5/tbu_profile.py"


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
    assert mode in ["real", "v4", "v3", "unlocked", "1650"]
    out = Path("runs") / f"blasted-{mode}"
    out.mkdir(parents=True, exist_ok=True)
    exe = Path("bin") / mode / "EFI/BOOT/BOOTX64.EFI"
    assert exe.exists(), f"Missing binary {exe}; run compile.py first."

    disk = out / "test.img"
    nv = out / "vars.fd"
    if fresh or not nv.exists():
        create_fresh_varstore(nv)
    create_esp_image(disk, exe)
    # A second, persistent virtual USB target keeps exports across launches.
    target = out / "capture.img"
    if not target.exists():
        with target.open("xb") as stream:
            stream.truncate(128 << 20)
        fat = PyFat()
        fat.mkfs(str(target), 32, label="BLASTED", volume_id=58105)
        fat.close()

    cmd = [
        str(QEMU_DIR / "qemu-system-x86_64.exe"),
        "-machine", "q35,accel=tcg",
        "-name", "Blasted Bios - T5810 Preview",
        "-rtc", "base=localtime",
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
        "-device", "usb-storage,drive=boot,removable=off,bootindex=1",
        "-drive", "if=none,id=cap,format=raw,file=capture.img",
        "-device", "usb-storage,drive=cap,removable=on,bootindex=2",
    ]
    print(f"Launching interactive QEMU ({mode}) — close QEMU window or press ESC in GUI to exit.")
    subprocess.run(cmd, cwd=out, check=True)
    # Only copy known output types to a new local folder after QEMU closes.
    import re
    from datetime import datetime
    with PyFatFS(str(target), read_only=True) as fs:
        exports = [f for f in fs.listdir("/") if re.fullmatch(
            r"T5810[0-9]{3}\.(BMP|TXT)|BB[123]-[0-9]{2}\.CFG", f)]
        if exports:
            dest = out / datetime.now().strftime("Exports-%Y%m%d-%H%M%S-%f")
            dest.mkdir()
            for name in exports:
                (dest / name).write_bytes(fs.readbytes(name))
            print(f"Saved exports to {dest.resolve()}")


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
            "-device", "usb-storage,drive=boot,removable=off,bootindex=1",
        ]
        with (self.out / "nvme.img").open("wb") as fixture:
            fixture.truncate(32 << 20)
        cmd += ["-device", "pcie-root-port,bus=pcie.0,id=rp4,addr=3,slot=4,chassis=4",
                "-drive", "if=none,id=nv,format=raw,file=nvme.img",
                "-device", "nvme,drive=nv,serial=TEST0001,bus=rp4,bootindex=0"]
        if self.out.name == "v4":
            target = self.out / "capture.img"
            with target.open("wb") as stream:
                stream.truncate(64 << 20)
            fat = PyFat()
            fat.mkfs(str(target), 32, label="T5810EXPORT", volume_id=58104)
            fat.close()
            with PyFatFS(str(target)) as fs:
                fs.writebytes("T5810000.BMP", b"existing")
                fs.writebytes("BB2-00.CFG", b"invalid profile")
            cmd += ["-drive", "if=none,id=cap,format=raw,file=capture.img",
                    "-device", "usb-storage,drive=cap,removable=on,bootindex=2"]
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
    assert mode in ["real", "v4", "v3", "unlocked"]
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

        if mode == "real":
            p, info = sess.screendump("real_dashboard.png")
            shots.append(p)
            chk(info[0] == 1024 and info[1] == 768, f"real_dashboard_gop_1024x768 ({info[0]}x{info[1]})")
            sess.send_key("f12")

            # Switch to OC & Power, move to Turbo Mode (editable in preview), stage an edit in RAM, open F10 and attempt Commit -> must be Write Protected
            sess.send_key("2")
            for _ in range(4):
                sess.send_key("down", wait_s=0.3)
            sess.send_key("spc")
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
            chk("USB capture unavailable" in log and read_esp_file(disk, "T5810000.BMP") is None,
                "fixed_drive_capture_refused")
            chk("COMMIT status=Write Protected" in log, "real_commit_hard_blocked_write_protected")
            chk("END T5810GUI status=OK" in log, "real_clean_exit")

        elif mode == "v4":
            p, info = sess.screendump("v4_dashboard.png")
            shots.append(p)
            chk(info[0] == 1024 and info[1] == 768, f"v4_dashboard_1024x768 ({info[0]}x{info[1]})")
            sess.send_key("f12", wait_s=2.0)
            sess.send_key("f8", wait_s=1.0)
            for key in ("f9", "down", "f4", "up", "f3", "right", "f4"):
                sess.send_key(key, wait_s=0.55)
            shots.append(sess.screendump("usb_profile.png")[0])
            sess.send_key("esc")
            sess.send_key("f5")
            sess.send_key("4")
            sess.send_key("down")
            sess.send_key("v")
            shots.append(sess.screendump("v4_q35_nvme_owner.png")[0])

            sess.send_key("2")
            p, _ = sess.screendump("v4_oc_power_gated.png")
            shots.append(p)

            sess.send_key("3")
            p, _ = sess.screendump("v4_memory_mrc_lock.png")
            shots.append(p)

            sess.send_key("5")
            p, _ = sess.screendump("v4_hardware_fans.png")
            shots.append(p)

            # Attempt to toggle TBU v3 in F9 on locked-v4 -> must be blocked and remain 0
            sess.send_key("f9")
            for _ in range(10):
                sess.send_key("tab", wait_s=0.25)
            sess.send_key("right", wait_s=0.5)
            sess.send_key("esc")

            sess.send_key("esc", wait_s=1.0)
            sess.wait_for_log_marker("END T5810GUI status=OK", timeout_s=20)
            log = sess.stop()

            chk("slot=4 depth=2 root=3.0 valid=1" in log and "owner=EDK2" in log, "live_root_and_owner")
            chk("arch=locked-v4" in log, "v4_archetype_locked_v4")
            chk("ucode=0xB000038 tbu=0" in log, "v4_ucode_and_tbu_zero")
            capture = out / "capture.img"
            chk(read_esp_file(capture, "T5810000.BMP") == b"existing", "usb_preserve_existing")
            chk("PROFILE_USB export=0 slot=2 status=Bad Buffer Size" in log, "truncated_profile_rejected")
            chk("PROFILE_USB export=1 slot=1 status=Success" in log and
                "PROFILE_USB export=0 slot=1 status=Success" in log and
                (read_esp_file(capture, "BB1-00.CFG") or b"").startswith(b"B581"), "usb_profile_round_trip")
            bmp = read_esp_file(capture, "T5810001.BMP")
            chk(bmp is not None and bmp[:2] == b"BM", "usb_bmp_created")
            with Image.open(io.BytesIO(bmp)) as screen:
                chk(screen.size == (1024, 768) and screen.getbbox() is not None, "usb_bmp_decoded")
            report = read_esp_file(capture, "T5810000.TXT") or b""
            chk(b"Above 4G Decoding" in report and b"PCI " in report and b"mock=1" in report,
                "usb_report_has_settings_and_pci")
            chk("TAB id=1 items=20 hidden=50" in log, "v4_oc_tab_hides_50_unlocked_and_tbu_fields")
            chk("TAB id=2 items=35 hidden=1" in log, "v4_memory_tab_hides_xmp_when_absent")
            chk("DXE_BLOCKED edit=10 reason=unsupported_arch tbu=0" in log, "v4_tbu_gated_off_in_f9")
            chk("END T5810GUI status=OK" in log, "v4_clean_exit")

        elif mode == "v3":
            # Boot 1: Stock microcode 0x43, C3=1, C6=1. Toggle TBU 0->1, verify C3/C6 warning,
            # edit OC profile & save slot 3, verify persisted 240B T5810ModConfig CRC32 + TBU=1.
            p, info = sess.screendump("v3_dashboard_stock.png")
            shots.append(p)
            chk(info[0] == 1024 and info[1] == 768, f"v3_dashboard_1024x768 ({info[0]}x{info[1]})")

            sess.send_key("2")
            sess.send_key("spc", wait_s=0.7)  # Row 0 = Haswell-EP v3 TBU Mode: 0 -> 1
            p, _ = sess.screendump("v3_oc_power_tbu_warn.png")
            shots.append(p)

            # Open F9, edit PL1 W (0->1) and save Slot 3 -> must preserve TbuV3Enabled=1 in NVRAM
            sess.send_key("f9")
            sess.send_key("right", wait_s=0.5)  # PL1 W +1
            sess.send_key("down", wait_s=0.3)
            sess.send_key("down", wait_s=0.3)   # Slot 3 (index 2)
            sess.send_key("s", wait_s=0.9)      # Save Slot 3 & persist T5810ModConfig
            p, _ = sess.screendump("v3_f9_tbu_saved.png")
            shots.append(p)
            sess.send_key("esc")

            # Switch to PCIe & Storage tab, move cursor to Setup +0x2A (Above 4G) to display +0x70 UI grayed dependency
            sess.send_key("4")
            sess.send_key("down")
            sess.send_key("down")
            sess.send_key("down")
            p, _ = sess.screendump("v3_pcie_above4g_dep.png")
            shots.append(p)

            sess.send_key("esc", wait_s=1.0)
            sess.wait_for_log_marker("END T5810GUI status=OK", timeout_s=20)
            log = sess.stop()

            chk("arch=locked-v3" in log, "v3_archetype_locked_v3")
            chk("ucode=0x43 tbu=0 tbuState=Stock Microcode Loaded cstateWarn=0" in log, "v3_boot1_stock_ucode_status")
            chk("TAB id=1 items=54 hidden=17" in log, "v3_oc_tab_exposes_tbu_toggle_and_33_conditional_controls")
            chk("EDIT modcfg_tbu_v3=1 c3=1 c6=1 cstate_warn=1" in log, "v3_tbu_toggle_on_triggers_c3_c6_warning")
            chk("DXE edit=0 value=1 tbu=1" in log, "v3_f9_profile_edit_preserves_tbu_on")
            chk("PROFILE_SAVE slot=2 status=Success tbu=1" in log, "v3_f9_slot_save_preserves_tbu_on")
            chk("END T5810GUI status=OK" in log, "v3_boot1_clean_exit")

            modcfg_on = read_esp_file(disk, "MODCFG.BIN")
            chk(modcfg_on is not None, "v3_boot1_modcfg_persisted")
            assert modcfg_on is not None
            validate_modcfg_with_p4v5(modcfg_on, expected_tbu=1)
            chk(True, "v3_boot1_modcfg_crc32_and_p4v5_compatible_tbu_1")

            # Boot 2 on SAME vars.fd + REV0.TXT: verify TBU=1 persists across reboot, Rev 0x0 Active displays,
            # loading saved slot preserves TBU=1, then toggling 1->0 via F9 + F10 Commit persists TBU=0.
            out2 = Path("runs") / "v3-rev0-toggle"
            out2.mkdir(parents=True, exist_ok=True)
            nv2 = out2 / "vars.fd"
            nv2.write_bytes(nv.read_bytes())
            disk2 = out2 / "test.img"
            create_esp_image(disk2, exe, extra_files={"REV0.TXT": b"rev0"})

            sess2 = QemuGuiSession(out2, disk2, nv2)
            sess2.start()
            try:
                sess2.wait_for_log_marker("START T5810GUI")
                p, _ = sess2.screendump("v3_dashboard_rev0_active.png")
                shots.append(p)

                # F9: Load Slot 3 (preserves tbu=1), Tab 10x to TBU v3, Left to toggle 1->0, close F9, F10 Commit
                sess2.send_key("f9")
                sess2.send_key("down", wait_s=0.3)
                sess2.send_key("down", wait_s=0.3)
                sess2.send_key("l", wait_s=0.6)
                for _ in range(10):
                    sess2.send_key("tab", wait_s=0.25)
                sess2.send_key("left", wait_s=0.6)  # TBU v3: 1 -> 0
                sess2.send_key("esc")
                sess2.send_key("f10")
                sess2.send_key("c", wait_s=1.0)
                sess2.send_key("esc", wait_s=1.0)
                sess2.wait_for_log_marker("END T5810GUI status=OK", timeout_s=20)
                log2 = sess2.stop()

                chk("ucode=0x0 tbu=1 tbuState=Rev 0x0 Active cstateWarn=1" in log2, "v3_boot2_rev0_active_and_tbu_preserved")
                chk("PROFILE_LOAD slot=2 status=EFI_SUCCESS name=Custom DXE tbu=1" in log2, "v3_boot2_slot_load_preserves_tbu_1")
                chk("DXE edit=10 value=0 tbu=0 cstate_warn=0" in log2, "v3_boot2_f9_toggle_tbu_off")
                chk("COMMIT_MODCFG status=EFI_SUCCESS tbu=0" in log2, "v3_boot2_f10_commit_tbu_0")
                chk("COMMIT status=EFI_SUCCESS verified=1" in log2, "v3_boot2_f10_verified")
                chk("END T5810GUI status=OK" in log2, "v3_boot2_clean_exit")

                modcfg_off = read_esp_file(disk2, "MODCFG.BIN")
                chk(modcfg_off is not None, "v3_boot2_modcfg_persisted")
                assert modcfg_off is not None
                validate_modcfg_with_p4v5(modcfg_off, expected_tbu=0)
                chk(True, "v3_boot2_modcfg_crc32_and_p4v5_compatible_tbu_0")
            except Exception:
                if sess2.proc and sess2.proc.poll() is None:
                    sess2.proc.kill()
                raise

        elif mode == "unlocked":
            p, info = sess.screendump("unlocked_dashboard.png")
            shots.append(p)
            chk(info[0] == 1024 and info[1] == 768, f"unlocked_dashboard_1024x768 ({info[0]}x{info[1]})")
            sess.send_key("minus")
            sess.send_key("equal")
            sess.send_key("down")
            sess.send_key("ret")
            shots.append(sess.screendump("classic_voltage.png")[0])
            sess.send_key("esc")
            sess.send_key("right")
            shots.append(sess.screendump("classic_system.png")[0])
            sess.send_key("left")
            shots.append(sess.screendump("classic_home_return.png")[0])
            with Image.open(out / "classic_home_return.png") as home, Image.open(out / "classic_system.png") as system:
                chk(home.getpixel((110, 97)) != system.getpixel((110, 97)) and
                    home.getpixel((208, 97)) != system.getpixel((208, 97)),
                    "active_underline_moves_between_tabs")

            sess.send_key("f9")
            sess.send_key("right", wait_s=0.5)
            for _ in range(10):
                sess.send_key("tab", wait_s=0.25)
            sess.send_key("right", wait_s=0.5)  # Must block TBU v3 on unlocked CPU
            sess.send_key("tab", wait_s=0.25)   # 11: Core max OC ratio
            sess.send_key("right", wait_s=0.4)  # 0 -> 32x (dynamic base ratio)
            sess.send_key("tab", wait_s=0.25)   # 12: VR current (1/8A)
            sess.send_key("right", wait_s=0.4)  # 0 -> 8 (1.0 A)
            sess.send_key("tab", wait_s=0.25)   # 13: SVID VCCIN mV
            for ch in "1900":
                sess.send_key(ch, wait_s=0.2)
            sess.send_key("ret", wait_s=0.4)
            sess.send_key("esc")
            # OC & Power tab: 8-core unlocked CPU dynamically hides unused 9C..24C bins (54 visible, 16 hidden)
            sess.send_key("2")
            p, _ = sess.screendump("unlocked_oc_power.png")
            shots.append(p)

            # Stage an edit on C75 or OC Feature (row 0 = OverClocking Feature -> toggle, or down to C75)
            sess.send_key("down")  # C75 Overclocking Lock
            sess.send_key("spc")   # Toggle C75 inverted polarity!

            # PCIe & Storage tab: show ReBAR GPU + edit ReBAR Enable
            sess.send_key("4")
            sess.send_key("ret")
            sess.send_key("down")
            shots.append(sess.screendump("classic_rebar_choices.png")[0])
            sess.send_key("ret")
            sess.send_key("down")
            sess.send_key("ret")
            sess.send_key("down")
            sess.send_key("esc")   # cancel the size change
            sess.send_key("up")
            p, _ = sess.screendump("unlocked_pcie_rebar.png")
            shots.append(p)

            sess.send_key("left")
            shots.append(sess.screendump("bios_versions.png")[0])
            for key in ("f11", "minus", "ret"):
                sess.send_key(key, wait_s=0.45)
            shots.append(sess.screendump("boot_priorities.png")[0])
            for key in ("f5", "esc"):
                sess.send_key(key, wait_s=0.35)
            for key in ("down", "spc", "f10", "c", "esc", "spc"):
                sess.send_key(key, wait_s=0.4)
            sess.send_key("7")
            for key in ("spc", "down", "spc", "up", "spc", "down", "spc"):
                sess.send_key(key, wait_s=0.4)
            for key in ("ret", "3", "5", "ret"):
                sess.send_key(key, wait_s=0.35)
            shots.append(sess.screendump("power_limits.png")[0])
            sess.send_key("3")
            shots.append(sess.screendump("chipset.png")[0])
            # Seven chipset fields, ECC, DIMM profile, then the A34 frequency list.
            for _ in range(9):
                sess.send_key("down", wait_s=0.25)
            sess.send_key("ret")
            for _ in range(13):
                sess.send_key("down", wait_s=0.22)
            shots.append(sess.screendump("ddr_rate.png")[0])
            sess.send_key("ret")
            sess.send_key("7")
            sess.send_key("right")
            sess.send_key("esc")
            sess.send_key("4")
            # Disabling retains shared fields. Re-enable and customize the cap.
            for key in ("spc", "spc", "down", "spc", "down", "down", "spc"):
                sess.send_key(key, wait_s=0.35)
            # Above 4G is now off. F10 must refuse before writing any store.
            for key in ("f10", "c", "esc", "spc", "up", "up", "up"):
                sess.send_key(key, wait_s=0.35)

            sess.send_key("down")
            sess.send_key("down")
            sess.send_key("spc")
            shots.append(sess.screendump("nvme_experimental.png")[0])
            sess.send_key("up")  # Keep the existing inspector navigation anchored at row 2.
            sess.send_key("v")
            shots.append(sess.screendump("nvme_owners.png")[0])
            sess.send_key("v")
            sess.send_key("v")
            sess.send_key("pgdn")
            for _ in range(4):
                sess.send_key("down", wait_s=0.25)
            shots.append(sess.screendump("slot2_split_inspector.png")[0])
            for _ in range(3):
                sess.send_key("down", wait_s=0.25)
            shots.append(sess.screendump("port_policy.png")[0])
            sess.send_key("spc")  # Dell global speed, Auto -> Gen1
            for key in ("pgdn", "pgdn", "down", "down", "down"):
                sess.send_key(key, wait_s=0.3)
            sess.send_key("spc")
            sess.send_key("esc")  # Return from detailed slot inspector.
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
            chk("DXE_BLOCKED edit=10 reason=unsupported_arch tbu=0" in log1, "unlocked_tbu_gated_off_in_f9")
            chk("DXE edit=11 value=32" in log1, "unlocked_f9_core_max_oc_ratio")
            chk("DXE edit=12 value=8" in log1, "unlocked_f9_vr_current_limit")
            chk("VOLTAGE staged field=13 value=1900" in log1, "unlocked_f9_svid_vccin_override")
            chk("arch=unlocked-v3" in log1, "unlocked_archetype_unlocked_v3")
            chk("TAB id=1 items=54 hidden=16" in log1, "unlocked_oc_tab_filters_to_detected_8_cores")
            chk("EDIT fid=1 c75_lock_enabled=1" in log1, "unlocked_c75_inverted_toggle_staged")
            chk("COMMIT_MODCFG status=EFI_SUCCESS tbu=0" in log1, "unlocked_modcfg_tbu_remains_0")
            chk("COMMIT status=EFI_SUCCESS verified=1" in log1, "unlocked_f10_commit_and_readback_verified")
            chk("END T5810GUI status=OK" in log1, "unlocked_boot1_clean_exit")

            modcfg_unl = read_esp_file(disk, "MODCFG.BIN")
            chk(modcfg_unl is not None, "unlocked_modcfg_persisted")
            assert modcfg_unl is not None
            chk("TOPOLOGY checks=14 q35=1 nvme=0" in log1, "slot_fixtures_and_live_q35_walk")
            chk("EDIT_BLOCKED fid=101 reason=Read-only firmware reference" in log1, "port_speed_read_only")
            chk("REBAR boot conflict" in log1, "legacy_boot_conflict_rejected")
            chk("BOOT_MENU moved=1" in log1 and "BOOT_MENU next=" in log1 and
                "BOOT_MENU reset" in log1, "uefi_priority_next_and_discard")
            chk("DEPENDENCY fid=151 blocked" in log1 and "EDIT fid=151 old=0 new=1" in log1,
                "fan_level_only_in_auto")
            chk("EDIT fid=172 old=3 new=1" in log1, "dell_link_speed_encoding")
            chk("EDIT fid=151 old=0 new=35" in log1, "fan_minimum_numeric_input")
            chk("EDIT nvme=1" in log1 and modcfg_unl[15] == 1, "nvme_opt_in_saved")
            chk("CHOICE open=Re-Size BAR Support count=2" in log1 and
                "CHOICE open=Re-Size BAR Size Limit count=9" in log1, "classic_value_menus")
            first_page = log1.split("TAB id=1 items=54 hidden=16")[1]
            chk("EDIT" not in first_page and "CHOICE" not in first_page,
                "classic_home_ignores_hidden_edits")
            import struct
            chk(struct.unpack_from("<HBBBH", modcfg_unl, 20 + 44) == (8, 32, 0, 0, 1900),
                "unlocked_modcfg_new_oc_fields_persisted")
            chk(log1.count("REBAR preset staged") == 2 and "EDIT modcfg_rebar=0" in log1,
                "rebar_toggle_stages_defaults")
            chk("TAB id=7" in log1 and "TAB id=6 items=" in log1 and "NAV save review" in log1,
                "firmware_power_and_save_navigation")
            chk("EDIT modcfg_rebar_size=8" in log1, "rebar_size_edit_after_preset")
            chk("REBAR dependency conflict" in log1 and log1.count("COMMIT status=EFI_SUCCESS") == 1,
                "rebar_conflict_blocked_before_commit")
            validate_modcfg_with_p4v5(modcfg_unl, expected_tbu=0)
            chk(True, "unlocked_modcfg_tbu_0_and_crc32_valid")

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
                chk("q35=1 nvme=1" in log2, "nvme_request_persisted_across_boot")
                chk("EXTENDED fan=35 link=1 rate=13" in log2, "native_policy_survives_reboot")
                chk("REBAR stores above=0 alloc=0 space=0 base=5 size=1" in log1 and
                    "REBAR stores above=1 alloc=1 space=2 base=0 size=0" in log2,
                    "rebar_all_five_dependencies_persisted")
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
    ap.add_argument("--interactive", metavar="MODE", choices=["real", "v4", "v3", "unlocked", "1650"],
                    help="Launch interactive QEMU window for manual keyboard/mouse navigation")
    ap.add_argument("--fresh", action="store_true", help="Reset interactive OVMF varstore before launch")
    ap.add_argument("modes", nargs="*", help="Modes to verify automatically (default: real v4 v3 unlocked)")
    args = ap.parse_args()

    if args.interactive:
        run_interactive(args.interactive, fresh=args.fresh)
        return

    modes = args.modes or ["real", "v4", "v3", "unlocked"]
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
