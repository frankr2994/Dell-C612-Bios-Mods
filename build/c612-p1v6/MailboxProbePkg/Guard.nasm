; x64 UEFI ABI. Private IDT is active on BSP only during guarded MSR calls.
; Write site is hard-restricted to MSR 0x150 and read-only opcodes 0x01, 0x10, 0x1C.
DEFAULT REL
SECTION .text
global ASM_PFX(ReadSafe)
global ASM_PFX(MailboxWriteReadCmdSafe)
global ASM_PFX(TrapGp)
extern ASM_PFX(PreviousGp)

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

; BOOLEAN MailboxWriteReadCmdSafe (UINT32 InterfaceLow24)
; ECX (arg1) = [23:16]=param2, [15:8]=param1, [7:0]=cmd.
; Enforces cmd in {0x01, 0x10, 0x1C}, forces EAX=0, EDX=(InterfaceLow24 & 0x00FFFFFF) | BIT31, ECX=0x150.
ASM_PFX(MailboxWriteReadCmdSafe):
    mov r8d, ecx
    and r8d, 0x00FFFFFF
    mov al, r8b
    cmp al, 0x01
    je .allowed
    cmp al, 0x10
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
    mov rax, [rax]  ; deliberate #GP on noncanonical address, no WRMSR in fixture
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
    lea rax, [ASM_PFX(MailboxWriteReadCmdSafe).site]
    cmp [rsp + 16], rax
    jne .chain
    lea rax, [ASM_PFX(MailboxWriteReadCmdSafe).resume]
.resume:
    mov [rsp + 16], rax
    xor r9d, r9d
    pop rax
    add rsp, 8
    iretq
.chain:
    pop rax
    jmp [ASM_PFX(PreviousGp)]
