DEFAULT REL
SECTION .text

global ASM_PFX(C612ReadMsr)
global ASM_PFX(C612GpHandler)
extern ASM_PFX(gC612OriginalGp)
extern ASM_PFX(gC612OriginalIdtr)

; BOOLEAN EFIAPI C612ReadMsr (UINT32 Index, UINT64 *Value).
; Called with interrupts disabled and a private temporary IDT on the current CPU.
ASM_PFX(C612ReadMsr):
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

ASM_PFX(C612GpHandler):
    push    rax
    lea     rax, [ASM_PFX(C612ReadMsr).read]
    cmp     [rsp + 16], rax          ; saved RIP after our push and #GP error code
    jne     .chain
    lea     rax, [ASM_PFX(C612ReadMsr).resume]
    mov     [rsp + 16], rax
    xor     r9d, r9d
    pop     rax
    add     rsp, 8
    iretq
.chain:
    mov     rax, [ASM_PFX(gC612OriginalGp)]
    test    rax, rax
    jz      .restore_and_retry
    pop     rax
    jmp     [ASM_PFX(gC612OriginalGp)]
.restore_and_retry:
    lidt    [ASM_PFX(gC612OriginalIdtr)]
    pop     rax
    add     rsp, 8
    iretq
