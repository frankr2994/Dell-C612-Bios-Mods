;------------------------------------------------------------------------------
; Safe RDMSR and WRMSR helpers with exact faulting/resume RIP symbols
; for #GP exception recovery (x64 MS ABI).
;------------------------------------------------------------------------------

    DEFAULT REL
    SECTION .text

global ASM_PFX(SafeReadMsr64Asm)
global ASM_PFX(gSafeRdmsrRip)
global ASM_PFX(gSafeRdmsrResumeRip)

global ASM_PFX(SafeWriteMsr64Asm)
global ASM_PFX(gSafeWrmsrRip)
global ASM_PFX(gSafeWrmsrResumeRip)

;------------------------------------------------------------------------------
; UINT64
; EFIAPI
; SafeReadMsr64Asm (
;   IN UINT32  Index   ; ECX
;   );
;------------------------------------------------------------------------------
ASM_PFX(SafeReadMsr64Asm):
ASM_PFX(gSafeRdmsrRip):
    rdmsr
ASM_PFX(gSafeRdmsrResumeRip):
    shl     rdx, 0x20
    or      rax, rdx
    ret

;------------------------------------------------------------------------------
; VOID
; EFIAPI
; SafeWriteMsr64Asm (
;   IN UINT32  Index,  ; ECX
;   IN UINT64  Value   ; RDX
;   );
;------------------------------------------------------------------------------
ASM_PFX(SafeWriteMsr64Asm):
    mov     eax, edx
    shr     rdx, 0x20
ASM_PFX(gSafeWrmsrRip):
    wrmsr
ASM_PFX(gSafeWrmsrResumeRip):
    ret
