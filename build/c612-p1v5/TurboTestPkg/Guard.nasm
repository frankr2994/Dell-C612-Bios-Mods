; x64 UEFI ABI. The private IDT is active only on the BSP during the MSR calls.
DEFAULT REL
SECTION .text
global ASM_PFX(ReadSafe)
global ASM_PFX(SelectSafe)
global ASM_PFX(TrapGp)
extern ASM_PFX(PreviousGp)

; Order the measurements on both sides of the register operation.
global ASM_PFX(Stamp)
ASM_PFX(Stamp):
    lfence
    rdtsc
    lfence
    shl rdx, 32
    or rax, rdx
    ret

ASM_PFX(ReadSafe):
    mov r8, rdx
    mov r9d, 1
.site:
    rdmsr
.resume:
    test r9d, r9d
    jz .done
    shl rdx, 32
    or rax, rdx
    mov [r8], rax
.done:
    mov eax, r9d
    ret

; Only 0 or BIT63 is possible. The transaction requires a zero original 1AC.
ASM_PFX(SelectSafe):
    mov r9d, 1
    movzx edx, cl
    shl edx, 31
    xor eax, eax
    mov ecx, 0x1ac
%if TEST_FIXTURE
    mov rax, 0x4000000000000000
.site:
    mov rax, [rax]  ; deliberate #GP on a noncanonical address, no WRMSR
%else
.site:
    wrmsr
%endif
.resume:
    mov eax, r9d
    ret

ASM_PFX(TrapGp):
    push rax
    lea rax, [ASM_PFX(ReadSafe).site]
    cmp [rsp + 16], rax
    jne .checkWrite
    lea rax, [ASM_PFX(ReadSafe).resume]
    jmp .resume
.checkWrite:
    lea rax, [ASM_PFX(SelectSafe).site]
    cmp [rsp + 16], rax
    jne .chain
    lea rax, [ASM_PFX(SelectSafe).resume]
.resume:
    mov [rsp + 16], rax
    xor r9d, r9d
    pop rax
    add rsp, 8
    iretq
.chain:
    pop rax
    jmp [ASM_PFX(PreviousGp)]
