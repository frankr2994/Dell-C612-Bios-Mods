; IA32 UEFI PEI ABI (cdecl). Zero writable globals (XIP flash safe!).
; Single RDMSR site + single WRMSR site hard-restricted to MSR 0x150 read-only opcodes:
;   {0x01, 0x02, 0x10, 0x12, 0x14, 0x18, 0x1A, 0x1C}, EAX=0, EDX=(low24 | BIT31).
SECTION .text
global ASM_PFX(PeiReadMsrSafe)
global ASM_PFX(PeiOcmbReadCmdSafe)
global ASM_PFX(PeiTrapGp)

; BOOLEAN EFIAPI PeiReadMsrSafe (UINT32 Msr, UINT64 *Out, UINT32 PrevGp)
ASM_PFX(PeiReadMsrSafe):
    push ebx
    push esi
    mov ecx, [esp + 12]       ; Msr
    mov esi, [esp + 20]       ; PrevGp (chained only on unexpected #GP)
    mov ebx, 1                ; success flag (cleared by PeiTrapGp on fault)
.site:
    rdmsr
.resume:
    test ebx, ebx
    jz .done
    mov ecx, [esp + 16]       ; Out
    mov [ecx], eax
    mov [ecx + 4], edx
.done:
    mov eax, ebx
    pop esi
    pop ebx
    ret

; BOOLEAN EFIAPI PeiOcmbReadCmdSafe (UINT32 InterfaceLow24, UINT32 PrevGp)
ASM_PFX(PeiOcmbReadCmdSafe):
    push ebx
    push esi
    mov edx, [esp + 12]
    and edx, 0x00FFFFFF
    cmp dl, 0x01
    je .allowed
    cmp dl, 0x02
    je .allowed
    cmp dl, 0x10
    je .allowed
    cmp dl, 0x12
    je .allowed
    cmp dl, 0x14
    je .allowed
    cmp dl, 0x18
    je .allowed
    cmp dl, 0x1A
    je .allowed
    cmp dl, 0x1C
    je .allowed
    xor eax, eax
    pop esi
    pop ebx
    ret
.allowed:
    mov esi, [esp + 16]       ; PrevGp
    mov ebx, 1
    or edx, 0x80000000
    xor eax, eax
    mov ecx, 0x150
%if TEST_FIXTURE
    mov ax, 0xFFF8
.site:
    mov gs, ax                ; deliberate Ring-0 #GP(0xFFF8) in fixture, zero WRMSR
%else
.site:
    wrmsr
%endif
.resume:
    mov eax, ebx
    pop esi
    pop ebx
    ret

; Ring-0 IA32 #GP handler (no privilege change -> [esp+0]=ErrCode, [esp+4]=EIP, [esp+8]=CS, [esp+12]=EFLAGS)
ASM_PFX(PeiTrapGp):
    push eax
    mov eax, ASM_PFX(PeiReadMsrSafe).site
    cmp [esp + 8], eax
    jne .checkWrite
    mov eax, ASM_PFX(PeiReadMsrSafe).resume
    jmp .recover
.checkWrite:
    mov eax, ASM_PFX(PeiOcmbReadCmdSafe).site
    cmp [esp + 8], eax
    jne .chain
    mov eax, ASM_PFX(PeiOcmbReadCmdSafe).resume
.recover:
    mov [esp + 8], eax
    xor ebx, ebx
    pop eax
    add esp, 4                ; pop #GP error code
    iretd
.chain:
    pop eax
    test esi, esi
    jz .halt
    jmp esi
.halt:
    cli
    hlt
    jmp .halt
