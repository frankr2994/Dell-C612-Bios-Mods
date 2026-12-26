; x64 UEFI ABI. Private #GP IDT installed locally per MSR call (safe on BSP or serialized AP).
; Strictly allowlisted MSR write sites (0 WRMSR instructions in UD4P_FIXTURE=1):
;   1. MailboxReadCmdSafe: MSR 0x150 read-only opcodes {01,02,10,12,14,18,1A,1C}, EAX=0, EDX|=BIT31.
;   2. LabWriteMsrSafe: ONLY {0x079 (16B-aligned), 0x08B (zero only), 0x0E2, 0x199, 0x1AC, 0x1AD, 0x1AE, 0x620}.
; Zero port OUT instructions anywhere in this binary.
DEFAULT REL
SECTION .text

global ASM_PFX(Ud4pStamp)
global ASM_PFX(Ud4pReadMsrSafe)
global ASM_PFX(Ud4pMailboxReadCmdSafe)
global ASM_PFX(Ud4pWriteMsrSafe)
global ASM_PFX(Ud4pTrapGp)
extern ASM_PFX(gUd4pPrevGp)

ASM_PFX(Ud4pStamp):
    lfence
    rdtsc
    lfence
    shl rdx, 32
    or  rax, rdx
    ret

; BOOLEAN EFIAPI Ud4pReadMsrSafe (UINT32 Msr [ecx], UINT64 *Value [rdx])
ASM_PFX(Ud4pReadMsrSafe):
    mov r8, rdx
    mov r9d, 1
.site:
    rdmsr
.resume:
    test r9d, r9d
    jz .done
    shl rdx, 32
    or  rax, rdx
    mov [r8], rax
.done:
    mov eax, r9d
    ret

; BOOLEAN EFIAPI Ud4pMailboxReadCmdSafe (UINT32 InterfaceLow24 [ecx])
ASM_PFX(Ud4pMailboxReadCmdSafe):
    mov r8d, ecx
    and r8d, 0x00FFFFFF
    mov al, r8b
    cmp al, 0x01
    je .allowed
    cmp al, 0x02
    je .allowed
    cmp al, 0x10
    je .allowed
    cmp al, 0x12
    je .allowed
    cmp al, 0x14
    je .allowed
    cmp al, 0x18
    je .allowed
    cmp al, 0x1A
    je .allowed
    cmp al, 0x1C
    je .allowed
    xor eax, eax
    ret
.allowed:
    mov r9d, 1
    mov edx, r8d
    or  edx, 0x80000000
    xor eax, eax
    mov ecx, 0x150
%if UD4P_FIXTURE
    mov rax, 0x4000000000000000
.site:
    mov rax, [rax]
%else
.site:
    wrmsr
%endif
.resume:
    mov eax, r9d
    ret

; BOOLEAN EFIAPI Ud4pWriteMsrSafe (UINT32 Msr [ecx], UINT64 Value [rdx])
ASM_PFX(Ud4pWriteMsrSafe):
    cmp ecx, 0x079
    je .check_ucode
    cmp ecx, 0x08B
    je .check_sign_zero
    cmp ecx, 0x0E2
    je .ok
    cmp ecx, 0x199
    je .ok
    cmp ecx, 0x1AC
    je .ok
    cmp ecx, 0x1AD
    je .ok
    cmp ecx, 0x1AE
    je .ok
    cmp ecx, 0x620
    je .ok
    xor eax, eax
    ret
.check_ucode:
    test rdx, 0x0F
    jnz .reject
    test rdx, rdx
    jz .reject
    jmp .ok
.check_sign_zero:
    test rdx, rdx
    jnz .reject
.ok:
    mov r9d, 1
    mov eax, edx
    shr rdx, 32
%if UD4P_FIXTURE
    mov r10, 0x4000000000000000
.site:
    mov r10, [r10]
%else
.site:
    wrmsr
%endif
.resume:
    mov eax, r9d
    ret
.reject:
    xor eax, eax
    ret

ASM_PFX(Ud4pTrapGp):
    push rax
    lea rax, [ASM_PFX(Ud4pReadMsrSafe).site]
    cmp [rsp + 16], rax
    jne .checkMbox
    lea rax, [ASM_PFX(Ud4pReadMsrSafe).resume]
    jmp .recover
.checkMbox:
    lea rax, [ASM_PFX(Ud4pMailboxReadCmdSafe).site]
    cmp [rsp + 16], rax
    jne .checkWrite
    lea rax, [ASM_PFX(Ud4pMailboxReadCmdSafe).resume]
    jmp .recover
.checkWrite:
    lea rax, [ASM_PFX(Ud4pWriteMsrSafe).site]
    cmp [rsp + 16], rax
    jne .chain
    lea rax, [ASM_PFX(Ud4pWriteMsrSafe).resume]
.recover:
    mov [rsp + 16], rax
    xor r9d, r9d
    pop rax
    add rsp, 8
    iretq
.chain:
    pop rax
    jmp [ASM_PFX(gUd4pPrevGp)]
