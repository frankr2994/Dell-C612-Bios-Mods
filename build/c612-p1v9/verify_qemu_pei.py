"""IA32 reset stub and HOB decoder shared with the F23f QEMU harness."""
import struct

# 16-byte header followed by two 1100-byte snapshots.
EXPECTED_HOB_SIZE = 2216
V4_HOB_GUID = bytes.fromhex("219c4e7a8b3f624d91e45c2b8a17d063")

STUB_ASM = r"""
; 4 KiB flat reset-vector + IA32 protected-mode XIP PEI test harness mapped at 0xFFFFF000..0xFFFFFFFF
ORG 0xFFFFF000
BITS 16

; Placed at 0xFFFFF000 - 32-bit harness code starts right after real-mode entry
start16:
    cli
    cld
    xor ax, ax
    mov ds, ax
    ; Load flat 32-bit GDT from ROM (CS=0xF000, offset = gdt_desc - 0xFFFF0000)
    o32 lgdt [cs:gdt_desc - 0xFFFF0000]
    mov eax, cr0
    or  eax, 1
    mov cr0, eax
    jmp dword 0x08:pm32

ALIGN 8
gdt_start:
    dq 0x0000000000000000        ; 0x00 null
    dq 0x00CF9A000000FFFF        ; 0x08 flat 32-bit code
    dq 0x00CF92000000FFFF        ; 0x10 flat 32-bit data
gdt_end:

gdt_desc:
    dw gdt_end - gdt_start - 1
    dd gdt_start

BITS 32
; RAM layout:
;   0x00080000 = stack top
;   0x00090000 = EFI_PEI_SERVICES table (0x100 bytes)
;   0x00090100 = pointer to EFI_PEI_SERVICES (PeiServices**)
;   0x00090104 = current HOB list base (starts at 0x00100000, migrated to 0x00200000)
;   0x00090108 = saved NotifyDescriptor pointer
;   0x0009010C = stage0 return status
;   0x00090110 = stage1 return status
;   0x00090200 = initial 32-bit IDT (32 entries = 256 bytes, #GP chained fallback)
;   0x00100000 = CAR HOB list buffer (16 KiB)
;   0x00200000 = Migrated Permanent-RAM HOB list buffer (16 KiB)

pm32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x00080000

    ; Zero RAM workspace 0x00090000..0x00090400
    mov edi, 0x00090000
    xor eax, eax
    mov ecx, 0x100
    rep stosd

    ; Populate mock EFI_PEI_SERVICES at 0x00090000
    mov dword [0x00090000 + 0x24], svc_notify_ppi
    mov dword [0x00090000 + 0x28], svc_get_boot_mode
    mov dword [0x00090000 + 0x30], svc_get_hob_list
    mov dword [0x00090000 + 0x34], svc_create_hob
    mov dword [0x00090100], 0x00090000
    mov dword [0x00090104], 0x00100000

    ; Initialize empty HOB list at 0x00100000 (PHIT + END)
    mov word  [0x00100000], 0x0001       ; EFI_HOB_TYPE_HANDOFF
    mov word  [0x00100002], 56           ; sizeof(EFI_HOB_HANDOFF_INFO_TABLE)
    mov word  [0x00100038], 0xFFFF       ; EFI_HOB_TYPE_END_OF_HOB_LIST
    mov word  [0x0010003A], 8

    ; Install valid 32-bit IDT (32 gates @ 0x00090200) so SetupPrivIdt tests copying existing IDT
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

    ; ---- STAGE 0: Call exact XIP V4PeiProbe EntryPoint in READ-ONLY PFLASH! ----
    ; EntryPoint(FileHandle=NULL, PeiServices=&mPeiServicesPtr)
    push dword 0x00090100
    push dword 0
    mov  eax, PEIM_ENTRY_VA
    call eax
    add  esp, 8
    mov  [0x0009010C], eax

    ; ---- SIMULATE CAR -> PERMANENT RAM HOB MIGRATION ----
    mov esi, 0x00100000
    mov edi, 0x00200000
    mov ecx, 0x1000           ; 16 KiB
    rep movsd
    ; Wipe CAR HOB buffer so stale pointers would fail immediately!
    mov edi, 0x00100000
    xor eax, eax
    mov ecx, 0x1000
    rep stosd
    mov dword [0x00090104], 0x00200000

    ; ---- STAGE 1: Fire registered NotifyPpi callback (OnMemoryDiscovered) XIP from PFLASH! ----
    mov ebx, [0x00090108]     ; NotifyDescriptor* (in flash .rdata!)
    test ebx, ebx
    jz   .skip_stage1
    mov eax, [ebx + 8]        ; NotifyDescriptor->Notify
    push dword 0              ; Ppi = NULL
    push ebx                  ; NotifyDescriptor
    push dword 0x00090100     ; PeiServices**
    call eax
    add  esp, 12
    mov  [0x00090110], eax
.skip_stage1:

    ; ---- Stream header + raw HOB list bytes to debugcon port 0x402 ----
    mov esi, msg_begin
    call put_str
    ; Emit Stage0 status, Stage1 status, NotifyDesc ptr, NotifyGuid ptr, NotifyFn ptr (5 dwords = 20B)
    mov eax, [0x0009010C]
    call put_hex32
    mov al, ','
    call put_ch
    mov eax, [0x00090110]
    call put_hex32
    mov al, ','
    call put_ch
    mov ebx, [0x00090108]
    mov eax, ebx
    call put_hex32
    mov al, ','
    call put_ch
    mov eax, [ebx + 4]
    call put_hex32
    mov al, ','
    call put_ch
    mov eax, [ebx + 8]
    call put_hex32
    mov al, 10
    call put_ch

    ; Dump migrated GUID HOB payload at 0x00200038 (24B EFI_HOB_GUID_TYPE + HOB_BYTES)
    mov esi, 0x00200038
    mov ecx, 24 + HOB_BYTES
.dump_loop:
    mov al, [esi]
    call put_hex8
    inc esi
    loop .dump_loop
    mov esi, msg_end
    call put_str

    ; Exit QEMU via isa-debug-exit (port 0x501)
    mov dx, 0x501
    mov al, 0x00
    out dx, al
.done:
    cli
    hlt
    jmp .done

; ---- Mock EFI_PEI_SERVICES implementations (IA32 cdecl) ----
; EFI_STATUS GetBootMode(PeiServices, &BootMode)
svc_get_boot_mode:
    mov eax, [esp + 8]
    mov dword [eax], 0        ; BOOT_WITH_FULL_CONFIGURATION
    xor eax, eax
    ret

; EFI_STATUS NotifyPpi(PeiServices, NotifyList)
svc_notify_ppi:
    mov eax, [esp + 8]
    mov [0x00090108], eax
    xor eax, eax
    ret

; EFI_STATUS GetHobList(PeiServices, &HobStart)
svc_get_hob_list:
    mov eax, [esp + 8]
    mov edx, [0x00090104]
    mov [eax], edx
    xor eax, eax
    ret

; EFI_STATUS CreateHob(PeiServices, UINT16 Type, UINT16 Length, VOID **Hob)
svc_create_hob:
    push ebx
    mov ebx, [0x00090104]
    add ebx, 56               ; right after PHIT
    movzx eax, word [esp + 12] ; Type
    mov [ebx], ax
    movzx ecx, word [esp + 16] ; Length
    add ecx, 7
    and ecx, ~7               ; 8-byte aligned HOB length
    mov [ebx + 2], cx
    mov dword [ebx + 4], 0
    ; Place END_OF_HOB_LIST right after
    mov word [ebx + ecx], 0xFFFF
    mov word [ebx + ecx + 2], 8
    mov eax, [esp + 20]       ; VOID **Hob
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

put_hex32:
    push ecx
    push ebx
    mov ebx, eax
    mov ecx, 8
.lp:
    rol ebx, 4
    mov al, bl
    and al, 0x0F
    cmp al, 10
    jb .d2
    add al, 'A' - 10
    jmp .o2
.d2:
    add al, '0'
.o2:
    call put_ch
    loop .lp
    pop ebx
    pop ecx
    ret

msg_begin: db "BEGIN_XIP_TEST", 10, 0
msg_end:   db 10, "END_XIP_TEST", 10, 0
msg_fault: db "UNEXPECTED_FAULT", 10, 0

; Reset vector at 0xFFFFFFF0 (offset 0xFF0 in this 4 KiB page)
TIMES 0xFF0 - ($ - $$) DB 0x90
BITS 16
    jmp start16
TIMES 0x1000 - ($ - $$) DB 0x90
"""


def parse_snapshot(buf: bytes, off: int) -> dict:
    (
        valid, stage, guard_ok, gp_self, c_eax, c_ecx, c_edx, uncore_bus, bus_src, boot_mode, tsc
    ) = struct.unpack_from("<IIIIIIIIIIQ", buf, off)
    p = off + 48
    msrs = {}
    for _ in range(26):
        m, v, val = struct.unpack_from("<IIQ", buf, p)
        msrs[m] = (v, val)
        p += 16
    # PCI block: 1E0(8), 1E1(11), 1E2(7), 1E3(11), 1E4(3), VCU(5), UBOX(17), MEI(6), LPC(3) = 71 dwords = 284B
    pci = struct.unpack_from("<71I", buf, p)
    p += 284
    mbox_ran = struct.unpack_from("<I", buf, p)[0]
    p += 4 + 15 * 20 + 2 * 24
    assert p - off == 1100
    return {
        "valid": valid, "stage": stage, "guard_ok": guard_ok, "gp_self": gp_self,
        "cpuid_eax": c_eax, "uncore_bus": uncore_bus, "bus_src": bus_src, "boot_mode": boot_mode,
        "tsc": tsc, "msrs": msrs,
        "mei_vid": pci[62], "lpc_vid": pci[68],
        "mbox_ran": mbox_ran,
    }
