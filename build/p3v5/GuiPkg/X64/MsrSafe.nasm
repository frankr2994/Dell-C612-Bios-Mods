;------------------------------------------------------------------------------
; Private temporary-IDT #GP-guarded RDMSR helper for T5810Gui.efi (x64 MS ABI).
; Strictly READ-ONLY: ZERO WRMSR opcodes in T5810Gui.efi!
; Never calls CpuArch->RegisterInterruptHandler(), avoiding EFI_ALREADY_STARTED
; conflicts on Dell A34 and chaining/restoring any pre-existing firmware #GP.
;------------------------------------------------------------------------------

    DEFAULT REL
    SECTION .text

global ASM_PFX(T5810GuiReadMsrAsm)
global ASM_PFX(T5810GuiGpHandler)
extern ASM_PFX(gT5810GuiOriginalGp)
extern ASM_PFX(gT5810GuiOriginalIdtr)

;------------------------------------------------------------------------------
; BOOLEAN
; EFIAPI
; T5810GuiReadMsrAsm (
;   IN  UINT32  Index,   ; ECX
;   OUT UINT64  *Value   ; RDX
;   );
; Called with interrupts disabled and a private temporary IDT active.
;------------------------------------------------------------------------------
ASM_PFX(T5810GuiReadMsrAsm):
    mov     r8, rdx
    mov     r9d, 1
.read:
    rdmsr
.resume:
    test    r9d, r9d
    jz      .return
    shl     rdx, 32
    or      rax, rdx
    mov     [r8], rax
.return:
    mov     eax, r9d
    ret

ASM_PFX(T5810GuiGpHandler):
    push    rax
    lea     rax, [ASM_PFX(T5810GuiReadMsrAsm).read]
    cmp     [rsp + 16], rax          ; saved RIP above pushed RAX (8) + #GP error code (8)
    jne     .chain
    lea     rax, [ASM_PFX(T5810GuiReadMsrAsm).resume]
    mov     [rsp + 16], rax
    xor     r9d, r9d
    pop     rax
    add     rsp, 8
    iretq
.chain:
    mov     rax, [ASM_PFX(gT5810GuiOriginalGp)]
    test    rax, rax
    jz      .restore_and_retry
    pop     rax
    jmp     [ASM_PFX(gT5810GuiOriginalGp)]
.restore_and_retry:
    lidt    [ASM_PFX(gT5810GuiOriginalIdtr)]
    pop     rax
    add     rsp, 8
    iretq
