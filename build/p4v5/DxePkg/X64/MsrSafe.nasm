;------------------------------------------------------------------------------
; Private temporary-IDT #GP-guarded RDMSR and WRMSR helpers (x64 MS ABI).
; Never relies on EFI_CPU_ARCH_PROTOCOL->RegisterInterruptHandler(), avoiding
; EFI_ALREADY_STARTED conflicts with stock Dell A34 CpuArchDxe and preserving
; any pre-existing firmware #GP handler via chaining or restore-and-retry.
;------------------------------------------------------------------------------

    DEFAULT REL
    SECTION .text

global ASM_PFX(T5810SafeReadMsrAsm)
global ASM_PFX(T5810SafeWriteMsrAsm)
global ASM_PFX(T5810MsrGpHandler)
extern ASM_PFX(gT5810OriginalGp)
extern ASM_PFX(gT5810OriginalIdtr)

;------------------------------------------------------------------------------
; BOOLEAN
; EFIAPI
; T5810SafeReadMsrAsm (
;   IN  UINT32  Index,   ; ECX
;   OUT UINT64  *Value   ; RDX
;   );
; Called with interrupts disabled and a private temporary IDT active.
;------------------------------------------------------------------------------
ASM_PFX(T5810SafeReadMsrAsm):
    mov     r8, rdx
    mov     r9d, 1
.read:
    rdmsr
.read_resume:
    test    r9d, r9d
    jz      .read_done
    shl     rdx, 32
    or      rax, rdx
    mov     [r8], rax
.read_done:
    mov     eax, r9d
    ret

;------------------------------------------------------------------------------
; BOOLEAN
; EFIAPI
; T5810SafeWriteMsrAsm (
;   IN UINT32  Index,    ; ECX
;   IN UINT64  Value     ; RDX
;   );
; Called with interrupts disabled and a private temporary IDT active.
;------------------------------------------------------------------------------
ASM_PFX(T5810SafeWriteMsrAsm):
    mov     eax, edx
    shr     rdx, 32
    mov     r9d, 1
.write:
    wrmsr
.write_resume:
    mov     eax, r9d
    ret

;------------------------------------------------------------------------------
; Vector 13 (#GP) gate installed in the private temporary IDT.
; Stack at entry: [rsp+0] = ErrorCode, [rsp+8] = Faulting RIP.
; After push rax: [rsp+8] = ErrorCode, [rsp+16] = Faulting RIP.
;------------------------------------------------------------------------------
ASM_PFX(T5810MsrGpHandler):
    push    rax
    lea     rax, [ASM_PFX(T5810SafeReadMsrAsm).read]
    cmp     [rsp + 16], rax
    jne     .check_write
    lea     rax, [ASM_PFX(T5810SafeReadMsrAsm).read_resume]
    mov     [rsp + 16], rax
    xor     r9d, r9d
    pop     rax
    add     rsp, 8
    iretq
.check_write:
    lea     rax, [ASM_PFX(T5810SafeWriteMsrAsm).write]
    cmp     [rsp + 16], rax
    jne     .chain
    lea     rax, [ASM_PFX(T5810SafeWriteMsrAsm).write_resume]
    mov     [rsp + 16], rax
    xor     r9d, r9d
    pop     rax
    add     rsp, 8
    iretq
.chain:
    mov     rax, [ASM_PFX(gT5810OriginalGp)]
    test    rax, rax
    jz      .restore_and_retry
    pop     rax
    jmp     [ASM_PFX(gT5810OriginalGp)]
.restore_and_retry:
    lidt    [ASM_PFX(gT5810OriginalIdtr)]
    pop     rax
    add     rsp, 8
    iretq
