"""End-to-end live QEMU Q35 verification for GA-X99-UD4P F23f Control & FullLab builds.

Part 1 — Live Read-Only PFLASH XIP PEI Verification (BOTH 16 MiB SPI images):
  Slices the exact 4 MiB FV_BB (0xC00000..0xFFFFFF) from X99UD4P-F23f-PeiProbe.bin AND
  X99UD4P-F23f-FullLab.bin, maps read-only at 0xFFC00000..0xFFFFFFFF in QEMU Q35, executes
  rebased V4PeiProbe XIP @ 0xFFD43EE4 (Stage 0 Pre-DRAM CAR -> HOB migration -> Stage 1 Post-DRAM),
  verifies Ring-0 #GP recovery on MSR 0x83F & 0x61E, Q35 LPC read, and valid HOB checksum.

Part 2 — Live x64 OVMF DXE Verification (UD4PModDxe-Fixture.efi & Production UD4PModDxe.efi):
  Scenario A (Fixture Default Boot + F9 Menu + Live Tests + Toggle uCode OFF + Save + Export USB + Continue):
    - Verifies default boot loads 0x0B000041 (rev 0 -> 0x0B000041), enters F9 Lab Menu, runs Live Tests ('t'),
      toggles Microcode Late-Load OFF ('1'), saves NVRAM ('s'), exports UD4PLAB-000.TXT ('e'), continues ('ret').
  Scenario B (Fixture Second Boot — Persisted NVRAM Rev-0 Mode + Red Safety Gate -> Load 'l' + Auto-Export):
    - Reuses persisted vars.fd! Verifies NVRAM MicrocodeMode=0 persisted -> CPU stays at Rev 0 -> Red Safety
      Gate triggers on ReadyToBoot -> pressing 'l' loads 0x0B000041 live before continuing!
  Scenario C (Production UD4PModDxe.efi on Q35 qemu64):
    - Verifies production binary loads cleanly in OVMF, #GP guard self-tests OK, detects non-406F1 CPU safely
      (zero unintended MSR writes), enters F9 menu, exports UD4PLAB-000.TXT, and exits cleanly.
"""
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "build/c612-p1v2"))
sys.path.insert(0, str(ROOT / "build/c612-p1v9"))

from run import PyFat, PyFatFS, code as OVMF_CODE, qemu as QEMU_DIR, variable_store
from verify_qemu_pei import STUB_ASM, EXPECTED_HOB_SIZE, V4_HOB_GUID, parse_snapshot

QEMU = QEMU_DIR / "qemu-system-x86_64.exe"
NASM = Path(os.environ["LOCALAPPDATA"]) / "bin/NASM/nasm.exe"

FV_BB_OFF = 0xC00000
FV_BB_LEN = 0x400000
PE32_FLASH_VA = 0xFFD43EE4
PE32_FV_OFF = 0x143EE4


def verify_f23f_xip_pei(img_path: Path):
    img = img_path.read_bytes()
    assert len(img) == 0x1000000
    fv_bb = bytearray(img[FV_BB_OFF:FV_BB_OFF + FV_BB_LEN])

    pe_hdr_off = struct.unpack_from("<I", fv_bb, PE32_FV_OFF + 0x3C)[0]
    ep_rva = struct.unpack_from("<I", fv_bb, PE32_FV_OFF + pe_hdr_off + 40)[0]
    ibase = struct.unpack_from("<I", fv_bb, PE32_FV_OFF + pe_hdr_off + 52)[0]
    assert ibase == PE32_FLASH_VA, f"Bad rebased ImageBase {hex(ibase)} != {hex(PE32_FLASH_VA)}"
    entry_va = ibase + ep_rva

    out = HERE / "runs" / f"qemu_xip_{img_path.stem}"
    out.mkdir(parents=True, exist_ok=True)
    asm_file = out / "stub.nasm"
    bin_file = out / "stub.bin"
    asm_file.write_text(STUB_ASM, encoding="ascii")

    r = subprocess.run(
        [str(NASM), "-f", "bin", f"-DPEIM_ENTRY_VA={hex(entry_va)}", f"-DHOB_BYTES={EXPECTED_HOB_SIZE}",
         str(asm_file), "-o", str(bin_file)],
        capture_output=True, text=True,
    )
    assert r.returncode == 0, f"NASM failed:\n{r.stderr}"
    stub = bin_file.read_bytes()
    assert len(stub) == 0x1000

    fv_bb[FV_BB_LEN - 0x1000:] = stub
    rom_file = out / "fv_bb_ro_test.bin"
    rom_file.write_bytes(bytes(fv_bb))
    dbg_file = out / "debug.txt"
    dbg_file.unlink(missing_ok=True)

    args = [
        str(QEMU),
        "-machine", "q35,accel=tcg", "-cpu", "qemu64", "-m", "128",
        "-net", "none", "-display", "none", "-no-reboot",
        "-device", "isa-debug-exit,iobase=0x501,iosize=0x01",
        "-debugcon", f"file:{dbg_file}", "-global", "isa-debugcon.iobase=0x402",
        "-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={rom_file}",
    ]
    subprocess.run(args, cwd=out, capture_output=True, text=True, timeout=30)
    txt = dbg_file.read_text(encoding="ascii", errors="replace")
    assert "UNEXPECTED_FAULT" not in txt, f"Unexpected fault in XIP run!\n{txt}"
    assert "BEGIN_XIP_TEST" in txt and "END_XIP_TEST" in txt, f"Incomplete XIP run:\n{txt}"

    lines = [l.strip() for l in txt.splitlines() if l.strip()]
    idx = lines.index("BEGIN_XIP_TEST")
    st0, st1, ndesc, nguid, nfn = [int(x, 16) for x in lines[idx + 1].split(",")]
    raw = bytes.fromhex(lines[idx + 2])
    assert st0 == 0 and st1 == 0
    assert PE32_FLASH_VA <= ndesc < PE32_FLASH_VA + 0x3000
    assert PE32_FLASH_VA <= nfn < PE32_FLASH_VA + 0x3000

    htype, hlen, _ = struct.unpack_from("<HHI", raw, 0)
    assert htype == 4 and hlen == 24 + EXPECTED_HOB_SIZE and raw[8:24] == V4_HOB_GUID
    hob = raw[24:]
    magic, ver, sz, cksum = struct.unpack_from("<IIII", hob, 0)
    assert magic == 0x31503456 and ver == 1 and sz == EXPECTED_HOB_SIZE
    assert cksum == ((sum(hob[:12]) + sum(hob[16:])) & 0xFFFFFFFF)
    s0 = parse_snapshot(hob, 16)
    s1 = parse_snapshot(hob, 16 + 1100)
    assert s0["valid"] == 1 and s0["guard_ok"] == 1 and s0["gp_self"] == 1 and s0["lpc_vid"] == 0x29188086
    assert s1["valid"] == 1 and s1["guard_ok"] == 1 and s1["gp_self"] == 1 and s1["tsc"] > s0["tsc"]
    print(f"[PASS] XIP PFLASH PEI verified on {img_path.name}: EP={hex(entry_va)} Stage0/1 OK, #GP OK, HOB cksum={hex(cksum)}")


ARMED_STUB_ASM = r"""
ORG 0xFFFFF000
BITS 16
start16:
    cli
    cld
    xor ax, ax
    mov ds, ax
    o32 lgdt [cs:gdt_desc - 0xFFFF0000]
    mov eax, cr0
    or  eax, 1
    mov cr0, eax
    jmp dword 0x08:pm32

ALIGN 8
gdt_start:
    dq 0x0000000000000000
    dq 0x00CF9A000000FFFF
    dq 0x00CF92000000FFFF
gdt_end:
gdt_desc:
    dw gdt_end - gdt_start - 1
    dd gdt_start

BITS 32
pm32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x00080000

    ; Enable Q35 ICH9 PMBASE = 0x0600 (00:1F.0 + 0x40 = 0x0601, + 0x44 = 0x80)
    mov dx, 0xCF8
    mov eax, 0x8000F840
    out dx, eax
    mov dx, 0xCFC
    mov eax, 0x00000601
    out dx, eax
    mov dx, 0xCF8
    mov eax, 0x8000F844
    out dx, eax
    mov dx, 0xCFC
    mov eax, 0x00000080
    out dx, eax

    ; Arm lower-bank CMOS 0x6A=0x5A, 0x6B=0xC5, 0x6C=0x55 (ports 0x70/0x71)
    mov dx, 0x70
    mov al, 0xEA
    out dx, al
    mov dx, 0x71
    mov al, 0x5A
    out dx, al
    mov dx, 0x70
    mov al, 0xEB
    out dx, al
    mov dx, 0x71
    mov al, 0xC5
    out dx, al
    mov dx, 0x70
    mov al, 0xEC
    out dx, al
    mov dx, 0x71
    mov al, 0x55
    out dx, al

    ; Zero RAM workspace + setup mock EFI_PEI_SERVICES
    mov edi, 0x00090000
    xor eax, eax
    mov ecx, 0x100
    rep stosd
    mov dword [0x00090000 + 0x20], svc_locate_ppi
    mov dword [0x00090000 + 0x24], svc_notify_ppi
    mov dword [0x00090000 + 0x28], svc_get_boot_mode
    mov dword [0x00090000 + 0x30], svc_get_hob_list
    mov dword [0x00090000 + 0x34], svc_create_hob
    mov dword [0x00090100], 0x00090000

    ; Install valid 32-bit IDT (32 gates @ 0x00090200)
    mov eax, unexpected_fault
    mov ecx, 32
    mov edi, 0x00090200
.fill_idt:
    mov [edi], ax
    mov word [edi + 2], 0x0008
    mov byte [edi + 4], 0
    mov byte [edi + 5], 0x8E
    mov edx, eax
    shr edx, 16
    mov [edi + 6], dx
    add edi, 8
    loop .fill_idt
    mov word  [0x00090310], 32 * 8 - 1
    mov dword [0x00090312], 0x00090200
    lidt [0x00090310]

    ; ---- BOOT #1 Stage 0 (Armed -> disarms 7A/7B, sets 7C=A1, writes postHFS/shdw1) ----
    call init_hob_100k
    push dword 0x00090100
    push dword 0
    mov  eax, PEIM_ENTRY_VA
    call eax
    add  esp, 8

    ; ---- BOOT #2 Stage 0 (Sees 7C=A1 -> measures Q35 PM1_TMR St0 BCLK -> sets 7C=A2) ----
    call init_hob_100k
    push dword 0x00090100
    push dword 0
    mov  eax, PEIM_ENTRY_VA
    call eax
    add  esp, 8

    ; ---- Simulate CAR -> RAM migration & Boot #2 Stage 1 (OnMemoryDiscovered -> 7C=A3) ----
    mov esi, 0x00100000
    mov edi, 0x00200000
    mov ecx, 0x1000
    rep movsd
    mov dword [0x00090104], 0x00200000
    mov ebx, [0x00090108]
    test ebx, ebx
    jz .dump_cmos
    mov eax, [ebx + 8]
    push dword 0
    push ebx
    push dword 0x00090100
    call eax
    add  esp, 12

.dump_cmos:
    mov esi, msg_cmos
    call put_str
    mov cl, 0x64
.cmos_lp:
    mov dx, 0x70
    mov al, cl
    or  al, 0x80
    out dx, al
    mov dx, 0x71
    in  al, dx
    call put_hex8
    inc cl
    cmp cl, 0x70
    jb .cmos_lp
    mov esi, msg_done
    call put_str
    mov dx, 0x501
    mov al, 0x00
    out dx, al
.hang:
    cli
    hlt
    jmp .hang

init_hob_100k:
    mov dword [0x00090104], 0x00100000
    mov word  [0x00100000], 0x0001
    mov word  [0x00100002], 56
    mov word  [0x00100038], 0xFFFF
    mov word  [0x0010003A], 8
    ret

svc_locate_ppi:
    mov eax, 0x8000000E
    ret
svc_get_boot_mode:
    mov eax, [esp + 8]
    mov dword [eax], 0
    xor eax, eax
    ret
svc_notify_ppi:
    mov eax, [esp + 8]
    mov [0x00090108], eax
    xor eax, eax
    ret
svc_get_hob_list:
    mov eax, [esp + 8]
    mov edx, [0x00090104]
    mov [eax], edx
    xor eax, eax
    ret
svc_create_hob:
    push ebx
    mov ebx, [0x00090104]
    add ebx, 56
    movzx eax, word [esp + 12]
    mov [ebx], ax
    movzx ecx, word [esp + 16]
    add ecx, 7
    and ecx, ~7
    mov [ebx + 2], cx
    mov dword [ebx + 4], 0
    mov word [ebx + ecx], 0xFFFF
    mov word [ebx + ecx + 2], 8
    mov eax, [esp + 20]
    mov [eax], ebx
    xor eax, eax
    pop ebx
    ret

unexpected_fault:
    mov esi, msg_fault
    call put_str
    mov dx, 0x501
    mov al, 0x01
    out dx, al
    cli
    hlt

put_ch:
    mov dx, 0x402
    out dx, al
    ret
put_str:
    lodsb
    test al, al
    jz .r
    call put_ch
    jmp put_str
.r:
    ret
put_hex8:
    push eax
    shr al, 4
    call .nib
    pop eax
    and al, 0x0F
.nib:
    cmp al, 10
    jb .d
    add al, 'A' - 10
    jmp put_ch
.d:
    add al, '0'
    jmp put_ch

msg_cmos:  db "CMOS_STRAP=", 0
msg_done:  db 10, "END_ARMED_TEST", 10, 0
msg_fault: db "UNEXPECTED_FAULT", 10, 0

TIMES 0xFF0 - ($ - $$) DB 0x90
BITS 16
    jmp start16
TIMES 0x1000 - ($ - $$) DB 0x90
"""


def verify_armed_strap_fixture():
    """Live QEMU Q35 read-only PFLASH test of V4PeiProbe-Fixture armed one-shot state machine (55->A1->A2->A3)."""
    import shutil
    genfw = ROOT / "toolchain/edk2/BaseTools/Bin/Win32/GenFw.exe"
    fix_peim = ROOT / "build/c612-p1v9/runs/V4PeiProbe-Fixture.efi"
    assert fix_peim.is_file()
    out = HERE / "runs/qemu_xip_armed_fixture"
    out.mkdir(parents=True, exist_ok=True)
    rebased = out / "V4PeiProbe-Fixture-rebased.efi"
    shutil.copyfile(fix_peim, rebased)
    r = subprocess.run([str(genfw), "--rebase", hex(PE32_FLASH_VA), "-o", str(rebased), str(rebased)],
                       capture_output=True, text=True)
    assert r.returncode == 0, f"GenFw rebase failed: {r.stderr}"
    pe_bytes = rebased.read_bytes()
    pe_off = struct.unpack_from("<I", pe_bytes, 0x3C)[0]
    ep_rva = struct.unpack_from("<I", pe_bytes, pe_off + 40)[0]
    entry_va = PE32_FLASH_VA + ep_rva

    asm_file = out / "stub_armed.nasm"
    bin_file = out / "stub_armed.bin"
    asm_file.write_text(ARMED_STUB_ASM, encoding="ascii")
    r2 = subprocess.run([str(NASM), "-f", "bin", f"-DPEIM_ENTRY_VA={hex(entry_va)}", str(asm_file), "-o", str(bin_file)],
                        capture_output=True, text=True)
    assert r2.returncode == 0, f"NASM failed: {r2.stderr}"
    stub = bin_file.read_bytes()
    assert len(stub) == 0x1000

    fv_bb = bytearray(b"\xff" * FV_BB_LEN)
    fv_bb[PE32_FV_OFF:PE32_FV_OFF + len(pe_bytes)] = pe_bytes
    fv_bb[FV_BB_LEN - 0x1000:] = stub
    rom_file = out / "fv_bb_armed_ro.bin"
    rom_file.write_bytes(bytes(fv_bb))
    dbg_file = out / "debug.txt"
    dbg_file.unlink(missing_ok=True)

    args = [
        str(QEMU),
        "-machine", "q35,accel=tcg", "-cpu", "qemu64", "-m", "128",
        "-net", "none", "-display", "none", "-no-reboot",
        "-device", "isa-debug-exit,iobase=0x501,iosize=0x01",
        "-debugcon", f"file:{dbg_file}", "-global", "isa-debugcon.iobase=0x402",
        "-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={rom_file}",
    ]
    subprocess.run(args, cwd=out, capture_output=True, text=True, timeout=30)
    txt = dbg_file.read_text(encoding="ascii", errors="replace")
    assert "UNEXPECTED_FAULT" not in txt and "END_ARMED_TEST" in txt, f"Armed fixture failed:\n{txt}"
    cmos_line = [l for l in txt.splitlines() if l.startswith("CMOS_STRAP=")][0]
    raw = bytes.fromhex(cmos_line.split("=", 1)[1].strip())
    assert len(raw) == 12
    post_hfs, st0_bclk, arm_lo, arm_hi, status, shdw1, st1_bclk = struct.unpack("<IHBBBBH", raw)
    assert arm_lo == 0x00 and arm_hi == 0x00, f"CMOS arm was NOT disarmed! ({arm_lo:02X} {arm_hi:02X})"
    assert status == 0xA3, f"Expected status 0xA3 (Boot2_Stage1_OK), got 0x{status:02X}"
    assert post_hfs == 0x60000195 and shdw1 == 0x01, f"Bad post_hfs={hex(post_hfs)} shdw1={hex(shdw1)}"
    assert st0_bclk > 0 and st1_bclk > 0, f"Expected live Q35 PM1_TMR BCLKs > 0, got st0={st0_bclk} st1={st1_bclk}"
    print(
        f"[PASS] XIP Armed Strap State Machine (55->A1->A2->A3) verified live in QEMU Q35: "
        f"arm=0000, st=A3, postHFS={hex(post_hfs)}, shdw1={shdw1:02X}, "
        f"St0={st0_bclk/10:.1f} MHz, St1={st1_bclk/10:.1f} MHz"
    )


def run_ovmf_dxe_boot(name: str, drv_efi: Path, loader_efi: Path, vars_path: Path, script_steps: list[tuple[bytes, list[str]]]):
    out = HERE / "runs" / f"ovmf_{name}"
    out.mkdir(parents=True, exist_ok=True)
    disk = out / "usb.img"
    with disk.open("wb") as f:
        f.truncate(64 << 20)
    fat = PyFat()
    fat.mkfs(str(disk), 32, label="UD4PLAB", volume_id=2026)
    fat.close()
    with PyFatFS(str(disk)) as fs:
        fs.makedirs("EFI/BOOT")
        fs.writebytes("EFI/BOOT/BOOTX64.EFI", loader_efi.read_bytes())
        fs.writebytes("UD4PModDxe.efi", drv_efi.read_bytes())

    serial = out / "serial.txt"
    serial.unlink(missing_ok=True)
    dbg = out / "debug.txt"
    dbg.unlink(missing_ok=True)

    nvme_img = out / "nvme.img"
    with nvme_img.open("wb") as f:
        f.truncate(16 << 20)

    args = [
        str(QEMU),
        "-machine", "q35,accel=tcg", "-cpu", "qemu64", "-smp", "2",
        "-m", "512", "-net", "none", "-display", "none", "-monitor", "stdio",
        "-debugcon", f"file:{dbg}", "-global", "isa-debugcon.iobase=0x402",
        "-serial", f"file:{serial}", "-no-reboot",
        "-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={OVMF_CODE}",
        "-drive", f"if=pflash,format=raw,unit=1,file={vars_path}",
        "-drive", f"if=none,id=usb,format=raw,file={disk}",
        "-device", "qemu-xhci,id=xhci,bus=pcie.0,addr=0x5.0",
        "-device", "usb-storage,drive=usb,bus=xhci.0,removable=on,bootindex=1",
        "-drive", f"if=none,id=nvme0,format=raw,file={nvme_img}",
        "-device", "pcie-root-port,id=rp1,bus=pcie.0,addr=0x3.0,chassis=1",
        "-device", "nvme,drive=nvme0,serial=UD4PTEST01,bus=rp1",
        "-device", "pcie-root-port,id=rp2,bus=pcie.0,addr=0x2.0,chassis=2",
    ]
    step_idx = 0
    with (out / "qemu.txt").open("wb") as qlog:
        proc = subprocess.Popen(args, cwd=out, stdin=subprocess.PIPE, stdout=qlog, stderr=qlog)
        try:
            for _ in range(240):
                time.sleep(0.5)
                if proc.poll() is not None:
                    break
                if serial.exists() and step_idx < len(script_steps):
                    sdata = serial.read_bytes()
                    trigger, keys = script_steps[step_idx]
                    if trigger in sdata:
                        for k in keys:
                            proc.stdin.write(f"sendkey {k} 80\n".encode())
                            proc.stdin.flush()
                            time.sleep(0.35)
                        step_idx += 1
            if proc.poll() is None:
                proc.stdin.write(b"quit\n")
                proc.stdin.flush()
                proc.wait(timeout=10)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()

    ser_txt = serial.read_text(encoding="ascii", errors="replace") if serial.exists() else ""
    dbg_txt = dbg.read_bytes() if dbg.exists() else b""
    assert b"ASSERT" not in dbg_txt, f"OVMF ASSERT in {name}!"
    assert "UD4P_LOADER done" in ser_txt, f"{name} did not finish cleanly!\nSerial:\n{ser_txt[-1200:]}"
    report = None
    with PyFatFS(str(disk), read_only=True) as fs:
        if fs.exists("UD4PLAB-000.TXT"):
            report = fs.readbytes("UD4PLAB-000.TXT").decode("ascii", errors="replace")
            (out / "UD4PLAB-000.TXT").write_text(report, encoding="ascii")
    return ser_txt, report


def main():
    # Part 1: Live PFLASH XIP PEI checks on BOTH 16 MiB F23f images + armed strap fixture
    verify_f23f_xip_pei(HERE / "runs/X99UD4P-F23f-PeiProbe.bin")
    verify_f23f_xip_pei(HERE / "runs/X99UD4P-F23f-FullLab.bin")
    verify_armed_strap_fixture()

    # Part 2: Live x64 OVMF DXE verification
    loader_efi = HERE / "runs/Ud4pTestLoader.efi"
    fix_efi = HERE / "runs/UD4PModDxe-Fixture.efi"
    prod_efi = HERE / "bin/UD4PModDxe.efi"
    assert loader_efi.is_file() and fix_efi.is_file() and prod_efi.is_file()

    # Shared NVRAM store for Boot 1 -> Boot 2 persistence verification
    shared_vars = HERE / "runs/ovmf_shared_vars.fd"
    shared_vars.write_bytes(variable_store("ud4p", False))

    # Boot 1 (Fixture): default Microcode ON -> F9 menu -> Live Test ('t') -> One-Shot Strap Arm ('k','y') ->
    # Toggle uCode OFF ('1') -> Save NVRAM ('s') -> Export USB ('e') -> Clear Strap ('x') -> Continue ('ret')
    ser1, rep1 = run_ovmf_dxe_boot(
        "fixture_boot1", fix_efi, loader_efi, shared_vars,
        [
            (b"Press F9 for Lab Menu", ["f9"]),
            (b"FullLab Control & Telemetry Menu", ["t"]),
            (b"Live test: 1AC", ["k"]),
            (b"ONE-SHOT 125.00 MHz", ["y"]),
            (b"One-shot 125MHz CMOS armed", ["1", "s", "e"]),
            (b"Exported UD4PLAB-000.TXT", ["x"]),
            (b"Cleared Strap CMOS", ["ret"]),
        ],
    )
    assert rep1 is not None, "Fixture Boot 1 did not export UD4PLAB-000.TXT!"
    assert "UCODE attempted=1 ok=1 found=1 verified=1" in rep1
    assert "rev=0B000041" in rep1
    assert "CONFIG ucode_mode=0" in rep1  # toggled OFF before export
    assert "EXP_UNCORE ran=1 req=32" in rep1 and "obs=28" in rep1
    assert "STRAP_TELEM valid=1 cpuio2=1" in rep1, f"Missing STRAP_TELEM in rep1:\n{rep1[-800:]}"
    assert "STRAP_CMOS arm=5AC5 st=55(Armed)" in rep1, f"Missing armed CMOS in rep1:\n{rep1[-800:]}"
    assert "BIFURC_TEST IntelSetup 0x17CD round-trip PASSED" in ser1, f"BIFURC_TEST failed in Boot 1:\n{ser1[-1200:]}"
    assert "PCIE_BIFURC IntelSetup OK | PCIE_1/4=x16 PCIE_2=x8x8 PCIE_3=x4x4" in rep1, f"Missing PCIE_BIFURC in rep1:\n{rep1[-800:]}"
    assert "QEMU NVMe Ctrl" in rep1 or "NVMe" in rep1, f"Missing live QEMU NVMe detection on 00:01.0 in rep1:\n{rep1[-800:]}"
    print("[PASS] OVMF Fixture Boot 1: Default 0x0B000041 load, HII ConfigAccess -> IntelSetup round-trip, live NVMe scan, F9 menu, [K]->[Y] CMOS arm & [X] clear, USB export verified!")

    # Boot 2 (Fixture, SAME vars.fd): NVRAM MicrocodeMode=0 persisted -> stays Rev 0 ->
    # Red Rev-0 Safety Gate triggers -> press 'l' to load 0x0B000041 live -> continues safely!
    ser2, _ = run_ovmf_dxe_boot(
        "fixture_boot2_rev0_gate", fix_efi, loader_efi, shared_vars,
        [
            (b"WARNING: 0x406F1 CPU IS AT MICROCODE REV 0", ["l"]),
        ],
    )
    assert "BIFURC_TEST IntelSetup persisted OK (IOU1=04 IOU0=03 IOU2=00)" in ser2, f"IntelSetup persistence failed:\n{ser2[-1000:]}"
    assert "Holding Rev 0x00000000" in ser2, f"Boot 2 did not persist Rev-0 mode!\n{ser2[-800:]}"
    assert "Loaded 0x0B000041" in ser2, f"Safety Gate [L] did not load 0x0B000041 live!\n{ser2[-800:]}"
    print("[PASS] OVMF Fixture Boot 2: NVRAM Microcode=OFF + IntelSetup bifurcation persistence + Red Safety Gate [L] verified!")

    # Boot 3 (Production UD4PModDxe.efi on non-Grantley qemu64): zero unintended writes + F9 menu + USB export!
    prod_vars = HERE / "runs/ovmf_prod_vars.fd"
    prod_vars.write_bytes(variable_store("ud4p", False))
    ser3, rep3 = run_ovmf_dxe_boot(
        "production_qemu64", prod_efi, loader_efi, prod_vars,
        [
            (b"Press F9 for Lab Menu", ["f9"]),
            (b"FullLab Control & Telemetry Menu", ["e"]),
            (b"Exported UD4PLAB-000.TXT", ["ret"]),
        ],
    )
    assert rep3 is not None, "Production Boot did not export UD4PLAB-000.TXT!"
    assert "BIFURC_TEST IntelSetup 0x17CD round-trip PASSED" in ser3, f"Prod BIFURC_TEST failed:\n{ser3[-1000:]}"
    assert "HOST guard=1 is406f1=0 grantley=0" in rep3
    assert "Skipped: CPU is not 0x406F1" in rep3
    assert "PCIE_1/4_3A (00:03.0):" in rep3 and "NVMe" in rep3
    assert "PCIE_2_2A   (00:02.0): Empty / No Link" in rep3
    assert "END UD4P_F23F_FULLLAB status=Success" in rep3
    print("[PASS] OVMF Production Boot: #GP guard OK, HII Bifurcation + live NVMe Identify OK, F9 menu & USB export verified!")
    print("\nALL LIVE QEMU XIP PEI + OVMF DXE VERIFICATION CHECKS PASSED!")


if __name__ == "__main__":
    main()
