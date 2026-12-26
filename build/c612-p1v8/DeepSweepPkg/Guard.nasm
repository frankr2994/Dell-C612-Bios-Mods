; x64 UEFI ABI. Private IDT is active on BSP only during guarded MSR calls.
; Two strictly fenced WRMSR sites (0 in FIXTURE=1):
;   1. MailboxReadCmdSafe: MSR 0x150 ONLY, EAX=0, read-only opcodes {01,02,10,12,14,18,1A,1C}.
;   2. MicroTestWriteSafe: MSRs {0x199, 0x1AC, 0x1AE} or MSR 0x150 with Cmd==0x11 ONLY.
DEFAULT REL
SECTION .text
global ASM_PFX(ReadSafe)
global ASM_PFX(MailboxReadCmdSafe)
global ASM_PFX(MicroTestWriteSafe)
global ASM_PFX(Stamp)
global ASM_PFX(TrapGp)
extern ASM_PFX(PreviousGp)

ASM_PFX(Stamp):
    lfence
    rdtsc
    lfence
    shl rdx, 32
    or rax, rdx
    ret

; BOOLEAN EFIAPI ReadSafe (UINT32 Msr [ecx], UINT64 *Value [rdx])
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

; BOOLEAN EFIAPI MailboxReadCmdSafe (UINT32 InterfaceLow24 [ecx])
; Allowlists read-only OC Mailbox commands {0x01, 0x02, 0x10, 0x12, 0x14, 0x18, 0x1A, 0x1C}.
ASM_PFX(MailboxReadCmdSafe):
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
    or edx, 0x80000000
    xor eax, eax
    mov ecx, 0x150
%if TEST_FIXTURE
    mov rax, 0x4000000000000000
.site:
    mov rax, [rax]  ; deliberate #GP in fixture, zero WRMSR
%else
.site:
    wrmsr
%endif
.resume:
    mov eax, r9d
    ret

; BOOLEAN EFIAPI MicroTestWriteSafe (UINT32 Msr [ecx], UINT64 Value [rdx])
; Allowlists ONLY:
;   - MSR 0x199 (IA32_PERF_CTL)
;   - MSR 0x1AC (TURBO_RATIO_LIMIT3)
;   - MSR 0x1AE (TURBO_RATIO_LIMIT1)
;   - MSR 0x150 (OC Mailbox) ONLY when (Value >> 32) & 0xFF == 0x11 and bit63 == 1
ASM_PFX(MicroTestWriteSafe):
    cmp ecx, 0x199
    je .ok
    cmp ecx, 0x1AC
    je .ok
    cmp ecx, 0x1AE
    je .ok
    cmp ecx, 0x150
    jne .reject
    mov r8, rdx
    shr r8, 32
    cmp r8b, 0x11
    jne .reject
    test r8d, 0x80000000
    jz .reject
.ok:
    mov r9d, 1
    mov eax, edx
    shr rdx, 32
%if TEST_FIXTURE
    mov r10, 0x4000000000000000
.site:
    mov r10, [r10]  ; deliberate #GP in fixture, zero WRMSR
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

ASM_PFX(TrapGp):
    push rax
    lea rax, [ASM_PFX(ReadSafe).site]
    cmp [rsp + 16], rax
    jne .checkMbox
    lea rax, [ASM_PFX(ReadSafe).resume]
    jmp .recover
.checkMbox:
    lea rax, [ASM_PFX(MailboxReadCmdSafe).site]
    cmp [rsp + 16], rax
    jne .checkMicro
    lea rax, [ASM_PFX(MailboxReadCmdSafe).resume]
    jmp .recover
.checkMicro:
    lea rax, [ASM_PFX(MicroTestWriteSafe).site]
    cmp [rsp + 16], rax
    jne .chain
    lea rax, [ASM_PFX(MicroTestWriteSafe).resume]
.recover:
    mov [rsp + 16], rax
    xor r9d, r9d
    pop rax
    add rsp, 8
    iretq
.chain:
    pop rax
    jmp [ASM_PFX(PreviousGp)]
