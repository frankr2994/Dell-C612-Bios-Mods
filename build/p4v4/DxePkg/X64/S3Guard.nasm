; Relocatable IA32 BSP replay. The table begins at page + 0x100.
SECTION .text
BITS 32
global ASM_PFX(ReplayStart)
global ASM_PFX(ReplayEnd)
ASM_PFX(ReplayStart):
    pushad
    mov esi, 0x11111111     ; patched at +2
    mov eax, 1
    cpuid
    cmp eax, 0x306f2
    jne .done
    mov ecx, 0x8b
    xor eax, eax
    xor edx, edx
    wrmsr
    mov eax, 1
    cpuid
    mov ecx, 0x8b
    rdmsr
    cmp edx, [esi-4]        ; observed cold BSP revision, zero for ON
    jne .done
    mov ecx, 0x194
    rdmsr
    test eax, 0x1e0000
    jnz .done
    mov edi, [esi]
    cmp edi, 16
    ja .done
    add esi, 4
.loop:
    test edi, edi
    jz .done
    mov ecx, [esi]
    cmp ecx, 0x150
    jne .write
    call .wait
    js .done
.write:
    mov eax, [esi+4]
    mov edx, [esi+8]
    wrmsr
    cmp ecx, 0x150
    jne .next
    call .wait
    js .done
    test dl, dl
    jnz .done
.next:
    add esi, 12
    dec edi
    jmp .loop
.done:
    popad
    xor eax, eax
    ret
.wait:
    mov ebx, 1000
.busy:
    pause
    rdmsr
    test edx, edx
    jns .ready
    dec ebx
    jnz .busy
    test edx, edx
.ready:
    ret
ASM_PFX(ReplayEnd):
BITS 64
