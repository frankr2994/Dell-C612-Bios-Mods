"""Automated QEMU/OVMF visual & functional verification suite (and interactive launcher) for C612Gui.efi."""
import argparse
import hashlib
import os
import re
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
    p.mkfs(str(disk), 32, label="C612GUI", volume_id=58103)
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
            current = "/"
            for part in rel.strip("/").split("/"):
                name = next((item for item in fs.listdir(current) if item.casefold() == part.casefold()), None)
                if name is None:
                    return None
                current = current.rstrip("/") + "/" + name
            return fs.readbytes(current)
    except Exception:
        pass
    return None


def read_esp_log(disk: Path) -> str:
    raw = read_esp_file(disk, "C612Gui.log")
    return raw.decode("ascii", errors="replace") if raw is not None else ""


def validate_modcfg_with_p4v5(raw: bytes, expected_tbu: int) -> None:
    import importlib.util
    spec = importlib.util.spec_from_file_location("tbu_profile", here.parents[1] / "build/p4v5/tbu_profile.py")
    assert spec is not None and spec.loader is not None
    tp = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(tp)
    assert len(raw) == tp.SIZE, f"Unexpected C612ModConfig size {len(raw)} != {tp.SIZE}"
    assert raw[tp.REQUEST] == expected_tbu, f"Expected TbuV3Enabled={expected_tbu}, got {raw[tp.REQUEST]}"
    # Round-trip through p4v5/tbu_profile.py to prove exact v0202 layout & CRC32 compatibility.
    flipped = tp.configure(raw, not bool(expected_tbu))
    assert flipped[tp.REQUEST] == (0 if expected_tbu else 1)
    restored = tp.configure(flipped, bool(expected_tbu))
    assert restored == raw, "C612ModConfig round-trip mismatch with p4v5/tbu_profile.py"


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
    assert mode in ["real", "v4", "v3", "unlocked"]
    out = Path("runs") / BOARD / f"interactive-{mode}"
    out.mkdir(parents=True, exist_ok=True)
    exe = Path("bin") / BOARD / mode / "EFI/BOOT/BOOTX64.EFI"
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
    def __init__(self, out: Path, disk: Path, nv: Path, sockets: int = 1, captures=()):
        self.out = out
        self.disk = disk
        self.nv = nv
        self.sockets = sockets
        self.captures = captures
        self.proc = None
        self.log_fh = None

    def start(self) -> None:
        cmd = [
            str(QEMU_DIR / "qemu-system-x86_64.exe"),
            "-machine", "q35,accel=tcg",
            "-cpu", "qemu64", "-smp", "4,sockets=2,cores=2,threads=1" if self.sockets == 2 else "1",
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
        with (self.out / "nvme.img").open("wb") as fixture:
            fixture.truncate(32 << 20)
        cmd += ["-device", "pcie-root-port,bus=pcie.0,id=rp4,addr=3,slot=4,chassis=4",
                "-drive", "if=none,id=nv,format=raw,file=nvme.img",
                "-device", "nvme,drive=nv,serial=TEST0001,bus=rp4,bootindex=0"]
        if self.captures:
            type9 = bytes.fromhex("09111f0901b10b030401000c0100000100") + b"Fixture Slot\0\0"
            (self.out / "type9.bin").write_bytes(type9)
            cmd += ["-no-reboot", "-smbios", "file=type9.bin",
                    "-smbios", "type=2,manufacturer=C612 OVMF,product=Fixture Baseboard,version=1"]
        for index, capture in enumerate(self.captures):
            cmd += ["-drive", f"if=none,id=cap{index},format=raw,file={capture.name}",
                    "-device", f"usb-storage,drive=cap{index},removable=on,bootindex={index + 2}"]
        self.log_fh = open(self.out / "qemu.txt", "wb")
        self.proc = subprocess.Popen(
            cmd, cwd=self.out, stdin=subprocess.PIPE, stdout=self.log_fh, stderr=self.log_fh
        )

    def read_log(self) -> str:
        log = read_esp_log(self.disk)
        serial = self.out / "serial.txt"
        return log or (serial.read_text(errors="replace") if serial.exists() else "")

    def wait_for_log_marker(self, marker: str, timeout_s: int = 90) -> None:
        for _ in range(timeout_s * 2):
            time.sleep(0.5)
            if self.proc.poll() is not None:
                raise RuntimeError((self.out / "qemu.txt").read_text(errors="ignore")[-600:])
            if marker in self.read_log():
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
        log_txt = self.read_log()
        (self.out / "C612Gui.log").write_text(log_txt, encoding="utf-8")
        return log_txt


def verify_mode(mode: str) -> tuple[int, list[Path]]:
    assert mode in ["real", "v4", "v3", "unlocked"]
    out = RUNS / BOARD / mode
    out.mkdir(parents=True, exist_ok=True)
    exe = Path("bin") / BOARD / mode / "EFI/BOOT/BOOTX64.EFI"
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
        sess.wait_for_log_marker("START C612GUI")

        if mode == "real":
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
            sess.wait_for_log_marker("END C612GUI status=OK", timeout_s=20)
            log = sess.stop()

            chk("canWrite=0" in log, "real_canWrite_is_0")
            chk("COMMIT status=Write Protected" in log, "real_commit_hard_blocked_write_protected")
            chk("END C612GUI status=OK" in log, "real_clean_exit")

        elif mode == "v4":
            p, info = sess.screendump("v4_dashboard.png")
            shots.append(p)
            chk(info[0] == 1280 and info[1] == 720, f"v4_dashboard_1280x720 ({info[0]}x{info[1]})")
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
            sess.wait_for_log_marker("END C612GUI status=OK", timeout_s=20)
            log = sess.stop()

            chk("slot=4 depth=2 root=3.0 valid=1" in log and "owner=EDK2" in log, "live_root_and_owner")
            chk("arch=locked-v4" in log, "v4_archetype_locked_v4")
            chk("ucode=0xB000038 tbu=0" in log, "v4_ucode_and_tbu_zero")
            chk("TAB id=1 items=20 hidden=50" in log, "v4_oc_tab_hides_50_unlocked_and_tbu_fields")
            chk("TAB id=2 items=17 hidden=1" in log, "v4_memory_tab_hides_xmp_when_absent")
            chk("DXE_BLOCKED edit=10 reason=unsupported_arch tbu=0" in log, "v4_tbu_gated_off_in_f9")
            chk("END C612GUI status=OK" in log, "v4_clean_exit")

        elif mode == "v3":
            # Boot 1: Stock microcode 0x43, C3=1, C6=1. Toggle TBU 0->1, verify C3/C6 warning,
            # edit OC profile & save slot 3, verify persisted 240B C612ModConfig CRC32 + TBU=1.
            p, info = sess.screendump("v3_dashboard_stock.png")
            shots.append(p)
            chk(info[0] == 1280 and info[1] == 720, f"v3_dashboard_1280x720 ({info[0]}x{info[1]})")

            sess.send_key("2")
            sess.send_key("ret", wait_s=0.7)  # Row 0 = Haswell-EP v3 TBU Mode: 0 -> 1
            p, _ = sess.screendump("v3_oc_power_tbu_warn.png")
            shots.append(p)

            # Open F9, edit PL1 W (0->1) and save Slot 3 -> must preserve TbuV3Enabled=1 in NVRAM
            sess.send_key("f9")
            sess.send_key("right", wait_s=0.5)  # PL1 W +1
            sess.send_key("down", wait_s=0.3)
            sess.send_key("down", wait_s=0.3)   # Slot 3 (index 2)
            sess.send_key("s", wait_s=0.9)      # Save Slot 3 & persist C612ModConfig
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
            sess.wait_for_log_marker("END C612GUI status=OK", timeout_s=20)
            log = sess.stop()

            chk("arch=locked-v3" in log, "v3_archetype_locked_v3")
            chk("ucode=0x43 tbu=0 tbuState=Stock Microcode Loaded cstateWarn=0" in log, "v3_boot1_stock_ucode_status")
            chk("TAB id=1 items=54 hidden=17" in log, "v3_oc_tab_exposes_tbu_toggle_and_33_conditional_controls")
            chk("EDIT modcfg_tbu_v3=1 c3=1 c6=1 cstate_warn=1" in log, "v3_tbu_toggle_on_triggers_c3_c6_warning")
            chk("DXE edit=0 value=1 tbu=1" in log, "v3_f9_profile_edit_preserves_tbu_on")
            chk("PROFILE_SAVE slot=2 status=Success tbu=1" in log, "v3_f9_slot_save_preserves_tbu_on")
            chk("END C612GUI status=OK" in log, "v3_boot1_clean_exit")

            modcfg_on = read_esp_file(disk, "MODCFG.BIN")
            chk(modcfg_on is not None, "v3_boot1_modcfg_persisted")
            assert modcfg_on is not None
            validate_modcfg_with_p4v5(modcfg_on, expected_tbu=1)
            chk(True, "v3_boot1_modcfg_crc32_and_p4v5_compatible_tbu_1")

            # Boot 2 on SAME vars.fd + REV0.TXT: verify TBU=1 persists across reboot, Rev 0x0 Active displays,
            # loading saved slot preserves TBU=1, then toggling 1->0 via F9 + F10 Commit persists TBU=0.
            out2 = Path("runs") / BOARD / "v3-rev0-toggle"
            out2.mkdir(parents=True, exist_ok=True)
            nv2 = out2 / "vars.fd"
            nv2.write_bytes(nv.read_bytes())
            disk2 = out2 / "test.img"
            create_esp_image(disk2, exe, extra_files={"REV0.TXT": b"rev0"})

            sess2 = QemuGuiSession(out2, disk2, nv2)
            sess2.start()
            try:
                sess2.wait_for_log_marker("START C612GUI")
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
                sess2.wait_for_log_marker("END C612GUI status=OK", timeout_s=20)
                log2 = sess2.stop()

                chk("ucode=0x0 tbu=1 tbuState=Rev 0x0 Active cstateWarn=1" in log2, "v3_boot2_rev0_active_and_tbu_preserved")
                chk("PROFILE_LOAD slot=2 status=EFI_SUCCESS name=Custom DXE tbu=1" in log2, "v3_boot2_slot_load_preserves_tbu_1")
                chk("DXE edit=10 value=0 tbu=0 cstate_warn=0" in log2, "v3_boot2_f9_toggle_tbu_off")
                chk("COMMIT_MODCFG status=EFI_SUCCESS tbu=0" in log2, "v3_boot2_f10_commit_tbu_0")
                chk("COMMIT status=EFI_SUCCESS verified=1" in log2, "v3_boot2_f10_verified")
                chk("END C612GUI status=OK" in log2, "v3_boot2_clean_exit")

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
            chk(info[0] == 1280 and info[1] == 720, f"unlocked_dashboard_1280x720 ({info[0]}x{info[1]})")

            sess.send_key("f9")
            sess.send_key("right", wait_s=0.5)
            for _ in range(10):
                sess.send_key("tab", wait_s=0.25)
            sess.send_key("right", wait_s=0.5)  # Must block TBU v3 on unlocked CPU
            sess.send_key("esc")
            # OC & Power tab: all 70 controls unlocked/visible (TBU v3 hidden)
            sess.send_key("2")
            p, _ = sess.screendump("unlocked_oc_power.png")
            shots.append(p)

            # Stage an edit on C75 or OC Feature (row 0 = OverClocking Feature -> toggle, or down to C75)
            sess.send_key("down")  # C75 Overclocking Lock
            sess.send_key("ret")   # Toggle C75 inverted polarity!

            # PCIe & Storage tab: show ReBAR GPU + edit ReBAR Enable
            sess.send_key("4")
            sess.send_key("ret")   # Toggle C612ModConfig ReBAR Enable
            p, _ = sess.screendump("unlocked_pcie_rebar.png")
            shots.append(p)

            sess.send_key("down")
            sess.send_key("ret")
            shots.append(sess.screendump("nvme_experimental.png")[0])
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
            sess.send_key("ret")
            # Open F10 Save & Exit Diff Modal -> capture before commit
            sess.send_key("f10")
            p, _ = sess.screendump("unlocked_f10_diff_modal.png")
            shots.append(p)

            # Commit & Verify to OVMF pflash, then exit
            sess.send_key("c", wait_s=1.0)
            sess.send_key("esc", wait_s=1.0)
            sess.wait_for_log_marker("END C612GUI status=OK", timeout_s=20)
            log1 = sess.stop()

            chk("DXE edit=0" in log1, "profile_power_edit")
            chk("DXE_BLOCKED edit=10 reason=unsupported_arch tbu=0" in log1, "unlocked_tbu_gated_off_in_f9")
            chk("arch=unlocked-v3" in log1, "unlocked_archetype_unlocked_v3")
            chk("TAB id=1 items=70 hidden=0" in log1, "unlocked_oc_tab_exposes_all_70_controls")
            chk("EDIT fid=1 c75_lock_enabled=1" in log1, "unlocked_c75_inverted_toggle_staged")
            chk("COMMIT_MODCFG status=EFI_SUCCESS tbu=0" in log1, "unlocked_modcfg_tbu_remains_0")
            chk("COMMIT status=EFI_SUCCESS verified=1" in log1, "unlocked_f10_commit_and_readback_verified")
            chk("END C612GUI status=OK" in log1, "unlocked_boot1_clean_exit")

            modcfg_unl = read_esp_file(disk, "MODCFG.BIN")
            chk(modcfg_unl is not None, "unlocked_modcfg_persisted")
            assert modcfg_unl is not None
            chk("TOPOLOGY checks=14 q35=1 nvme=0" in log1, "slot_fixtures_and_live_q35_walk")
            chk("EDIT_BLOCKED fid=101 reason=Read-only firmware reference" in log1, "port_speed_read_only")
            chk("EDIT nvme=1" in log1 and modcfg_unl[15] == 1, "nvme_opt_in_saved")
            validate_modcfg_with_p4v5(modcfg_unl, expected_tbu=0)
            chk(True, "unlocked_modcfg_tbu_0_and_crc32_valid")

            # --- Boot 2 on the SAME vars.fd pflash: Verify Safe Mode after 2 simulated failures ---
            out_sm = Path("runs") / BOARD / "unlocked-safemode"
            out_sm.mkdir(parents=True, exist_ok=True)
            nv_sm = out_sm / "vars.fd"
            nv_sm.write_bytes(nv.read_bytes())  # Carry forward committed pflash!
            disk_sm = out_sm / "test.img"
            create_esp_image(disk_sm, exe, extra_files={"SIMFAIL.TXT": b"2fail"})

            sess2 = QemuGuiSession(out_sm, disk_sm, nv_sm)
            sess2.start()
            try:
                sess2.wait_for_log_marker("START C612GUI")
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
                sess2.wait_for_log_marker("END C612GUI status=OK", timeout_s=20)
                log2 = sess2.stop()

                chk("WATCHDOG_SIM apply1=1 apply2=1 apply3=0 safemode=1 attempts=2" in log2, "safemode_2fail_triggers_on_boot3")
                chk("q35=1 nvme=1" in log2, "nvme_request_persisted_across_boot")
                chk("safemode=1" in log2, "safemode_banner_active_at_start")
                chk("WATCHDOG_CLEAR status=Success safemode=0" in log2, "safemode_f9_clear_persisted")
                chk("END C612GUI status=OK" in log2, "unlocked_safemode_clean_exit")
            except Exception:
                if sess2.proc and sess2.proc.poll() is None:
                    sess2.proc.kill()
                raise
    except Exception:
        if sess.proc and sess.proc.poll() is None:
            sess.proc.kill()
        raise

    chk("BOARD t5810 native=0 peer=0 packages=1 external=6 internal=0 tbu_available=1" in
        (out / "C612Gui.log").read_text(encoding="utf-8"), "t5810 identity rejects the peer and retains six slots")
    print(f"=== {mode} COMPLETE: {checks} checks PASS, {len(shots)} PNGs captured ===", flush=True)
    return checks, shots


def verify_t7810(mode: str, sockets: int) -> tuple[int, list[Path]]:
    out = RUNS / BOARD / f"{mode}-{sockets}s"
    out.mkdir(parents=True, exist_ok=True)
    exe = Path("bin") / BOARD / mode / "EFI/BOOT/BOOTX64.EFI"
    disk, nv = out / "test.img", out / "vars.fd"
    create_fresh_varstore(nv)
    create_esp_image(disk, exe)
    session = QemuGuiSession(out, disk, nv, sockets)
    shots = []
    session.start()
    try:
        session.wait_for_log_marker("START C612GUI")
        session.send_key("5")
        shots.append(session.screendump("telemetry.png")[0])
        session.send_key("2")
        session.send_key("ret")
        shots.append(session.screendump("no-tbu.png")[0])
        session.send_key("4")
        shots.append(session.screendump("iio-topology.png")[0])
        if mode != "real":
            session.send_key("down")
            session.send_key("ret")
            session.send_key("v")
            shots.append(session.screendump("nvme-owner.png")[0])
            session.send_key("f10")
            session.send_key("c")
        session.send_key("esc")
        session.wait_for_log_marker("END C612GUI status=OK", timeout_s=20)
        log = session.stop()
    finally:
        if session.proc and session.proc.poll() is None:
            session.stop()
    expected_internal = 2 if sockets == 2 and mode not in ("real", "v4") else 0
    checks = [
        (f"BOARD t7810 native=0 peer=0 packages={sockets} external=6 internal={expected_internal} tbu_available=0" in log,
         "identity, package count, external slots, internal topology and NoTBU"),
        ("END C612GUI status=OK" in log, "clean exit"),
        ("EDIT_BLOCKED modcfg_tbu_v3=0 reason=notbu_board" in log, "T7810 TBU edit blocked"),
    ]
    for category, channels in (("TEMP", list(range(10))), ("FAN", [0, 1, 2, 3, 4, 6])):
        for row, channel in enumerate(channels):
            present = int(mode != "real" and (channel != 1 or sockets == 2))
            checks.append((f"EC {category} row={row} channel={channel} valid={present}" in log,
                           f"EC {category} row {row} mapped to {channel}"))
    if mode != "real":
        import zlib
        config = read_esp_file(disk, "MODCFG.BIN")
        valid = (config is not None and len(config) == 240 and config[:4] == b"7810" and
                 config[15] == 1 and int.from_bytes(config[8:12], "little") ==
                 zlib.crc32(config[:8] + bytes(4) + config[12:]))
        checks += [("EDIT nvme=1" in log and valid, "NVMe toggle committed with board magic and CRC"),
                   ("owner=EDK2" in log, "live NVMe owner")]
    for ok, description in checks:
        assert ok, f"{mode} {sockets}S: {description}"
    return len(checks), shots


def verify_snapshots(mode: str, sockets: int) -> tuple[int, list[Path]]:
    """Exercise F7/F8/F10 over a real EFI filesystem and disposable USB media."""
    out = RUNS / BOARD / f"snapshot-{mode}-{sockets}s"
    out.mkdir(parents=True, exist_ok=True)
    suite = here.parent / "c612-p4v2/bin" / BOARD
    gui = Path("bin") / BOARD / mode / "EFI/BOOT/BOOTX64.EFI"
    boot, capture, nv = out / "test.img", out / "export.img", out / "vars.fd"
    targets = [capture]
    if mode == "unlocked":
        targets.append(out / "second.img")

    create_fresh_varstore(nv)
    dxe_mode = "real" if mode == "real" else "unlocked"
    create_esp_image(boot, suite / "harness/C612DxeHarness.efi", {
        "C612Gui.efi": gui.read_bytes(),
        "C612ModInitDxe.efi": (suite / dxe_mode / "C612ModInitDxe.efi").read_bytes(),
        "SCENARIO.TXT": f"snapshot-{mode}\n".encode(),
    })
    for index, target in enumerate(targets, 1):
        with target.open("wb") as stream:
            stream.truncate(64 << 20)
        fat = PyFat()
        fat.mkfs(str(target), 32, label=f"C612USB{index}", volume_id=61280 + index)
        fat.close()

    session = QemuGuiSession(out, boot, nv, sockets, targets)
    shots = []
    session.start()
    try:
        session.wait_for_log_marker("START C612GUI")
        session.send_key("f7")
        session.wait_for_log_marker("F7 flight viewer status=Success")
        shots.append(session.screendump("F7-flight-log.png")[0])
        session.send_key("pgdn")
        shots.append(session.screendump("F7-flight-log-page2.png")[0])
        assert shots[0].read_bytes() != shots[1].read_bytes(), "F7 PageDown did not move the viewport"
        session.send_key("esc")
        session.send_key("f8")
        if len(targets) > 1:
            shots.append(session.screendump("F8-volume-picker.png")[0])
            session.send_key("ret")
        session.wait_for_log_marker("USB snapshot status=Success capture=1")
        shots.append(session.screendump("F8-usb-confirmation.png")[0])

        captures = ["01-flight-log.txt", "02-hardware-probe.txt", "03-config-state.txt",
                    "PRIVATE-DO-NOT-UPLOAD.txt", "nvram/Setup.bin", "nvram/IntelSetup.bin",
                    "nvram/BifurcationData.bin", "nvram/ModConfig.bin"]
        stem = f"C612-LOGS/{BOARD.upper()}/CAP_"
        locations = [p for p in targets if read_esp_file(p, stem + "0001/01-flight-log.txt")]
        assert len(locations) == 1, "capture was written to zero or multiple volumes"
        target = locations[0]
        first = {name: read_esp_file(target, stem + "0001/" + name) for name in captures}
        assert all(first.values()), "CAP_0001 is incomplete"
        session.send_key("f8")
        if len(targets) > 1:
            session.send_key("ret")
        session.wait_for_log_marker("USB snapshot status=Success capture=2")
        session.send_key("esc")
        session.send_key("f10")
        shots.append(session.screendump("F10-reboot-menu.png")[0])
        if mode == "real":
            session.send_key("ret")
            session.proc.wait(timeout=20)
        else:
            session.send_key("down")
            session.send_key("ret")
            session.proc.wait(timeout=20)
        log = session.stop()
    finally:
        if session.proc and session.proc.poll() is None:
            session.stop()

    assert all(read_esp_file(target, stem + "0001/" + name) == data for name, data in first.items())
    assert all(read_esp_file(target, stem + "0002/" + name) for name in captures)
    assert not read_esp_file(boot, stem + "0001/01-flight-log.txt")
    flight = first["01-flight-log.txt"]
    hardware = first["02-hardware-probe.txt"]
    config = first["03-config-state.txt"]
    assert b"ModInitMain entry" in flight and b"NVMe policy verdict=" in flight
    assert f"packages={sockets}".encode() in flight and b"MSR 13A" in flight.upper()
    assert all(record in hardware for record in (b"SMBIOS Type 1", b"SMBIOS Type 2",
                                                    b"SMBIOS Type 9 Fixture Slot", b"downstream_bus=01"))
    assert all(name in hardware for name in (b"VAR Setup", b"VAR IntelSetup", b"VAR BifurcationData",
                                             b"VAR SLOTS DATA", b"attributes=0x", b"NVMe BY_DRIVER"))
    assert b"Loaded ModConfig" in config and b"Staged Setup/IntelSetup changes=" in config
    assert len(first["nvram/Setup.bin"]) == 0x3F1 and len(first["nvram/IntelSetup.bin"]) == 0x165E
    assert first["nvram/BifurcationData.bin"] == bytes([1, 2, 3, 4, 0, 0, 0, 0])
    assert len(first["nvram/ModConfig.bin"]) == 240
    assert (b"IIO 1 (Socket 1) Internal Topology" in hardware) == (BOARD == "t7810")
    assert (b"EC temperatures=10 fans=6" if BOARD == "t7810" else b"EC temperatures=9 fans=5") in hardware
    assert ("RESET type=cold write_protected=1" if mode == "real" else "RESET type=warm write_protected=0") in log
    pflash = nv.read_bytes()
    marker = "C612NextBoot".encode("utf-16le") + b"\0\0"
    request = pflash.find(marker)
    if mode == "real":
        assert request == -1 and read_esp_file(boot, "C612Gui.log") is None
    else:
        import struct
        import zlib
        payload = pflash[request + len(marker):request + len(marker) + 12]
        assert request >= 0 and len(payload) == 12
        magic, board, version, target, crc = struct.unpack("<4sHBBI", payload)
        assert (magic, board, version, target, crc) == (b"C6NB", int(BOARD[1:]), 1, 1, zlib.crc32(payload[:8]))
    print(f"  PASS {BOARD} {mode} {sockets}S F7, two USB captures and F10", flush=True)
    return 18, shots


def main() -> None:
    global BOARD, RUNS
    ap = argparse.ArgumentParser(description="C612Gui.efi QEMU/OVMF test & interactive launcher")
    ap.add_argument("--board", choices=("t5810", "t7810"), required=True)
    ap.add_argument("--run-label", default="default", help="Isolate repeat runs under runs/<label>")
    ap.add_argument("--sockets", type=int, choices=(1, 2))
    ap.add_argument("--interactive", metavar="MODE", choices=["real", "v4", "v3", "unlocked"],
                    help="Launch interactive QEMU window for manual keyboard/mouse navigation")
    sections = ap.add_mutually_exclusive_group()
    sections.add_argument("--snapshots-only", action="store_true", help="Run the FAT32 export and reboot tests")
    sections.add_argument("--regression-only", action="store_true", help="Run the existing Setup GUI tests")
    ap.add_argument("--fresh", action="store_true", help="Reset interactive OVMF varstore before launch")
    ap.add_argument("modes", nargs="*", help="Modes to verify automatically (default: real v4 v3 unlocked)")
    args = ap.parse_args()
    BOARD = args.board
    if not re.fullmatch(r"[a-zA-Z0-9_-]+", args.run_label):
        ap.error("run label must be a simple directory name")
    RUNS = Path("runs") / args.run_label
    if BOARD == "t5810" and args.sockets == 2:
        ap.error("T5810 is single-socket")

    if args.interactive:
        run_interactive(args.interactive, fresh=args.fresh)
        return

    modes = args.modes or ["real", "v4", "v3", "unlocked"]
    total_checks = 0
    all_shots: list[Path] = []
    for m in ([] if args.snapshots_only else modes):
        c, s = (verify_mode(m) if BOARD == "t5810" else
                verify_t7810(m, args.sockets or (1 if m in ("real", "v4") else 2)))
        total_checks += c
        all_shots.extend(s)

    for mode in (() if args.regression_only else ("real", "unlocked")):
        if args.snapshots_only and args.modes and mode not in args.modes:
            continue
        sockets = args.sockets or (2 if BOARD == "t7810" and mode == "unlocked" else 1)
        checks, shots = verify_snapshots(mode, sockets)
        total_checks += checks
        all_shots.extend(shots)
    print(f"\nALL MODES PASS: {total_checks} checks, {len(all_shots)} screenshots captured:")
    for s in all_shots:
        print(f"  {s.resolve()}")


if __name__ == "__main__":
    main()
