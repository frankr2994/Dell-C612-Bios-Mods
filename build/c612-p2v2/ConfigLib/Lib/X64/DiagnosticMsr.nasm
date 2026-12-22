DEFAULT REL
SECTION .text

global ASM_PFX(C612DiagnosticReadMsr)
global ASM_PFX(C612DiagnosticGpHandler)
extern ASM_PFX(gC612DiagnosticOriginalGp)

; BOOLEAN EFIAPI C612DiagnosticReadMsr (UINT32 Index, UINT64 *Value).
; Called with interrupts disabled and a private copy of the current CPU's IDT.
ASM_PFX(C612DiagnosticReadMsr):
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

ASM_PFX(C612DiagnosticGpHandler):
    push    rax
    lea     rax, [ASM_PFX(C612DiagnosticReadMsr).read]
    cmp     [rsp + 16], rax          ; saved RIP after our push and #GP error code
    jne     .chain
    lea     rax, [ASM_PFX(C612DiagnosticReadMsr).resume]
    mov     [rsp + 16], rax
    xor     r9d, r9d
    pop     rax
    add     rsp, 8
    iretq
.chain:
    pop     rax
    jmp     [ASM_PFX(gC612DiagnosticOriginalGp)]
