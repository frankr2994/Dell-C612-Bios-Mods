;------------------------------------------------------------------------------
; Safe RDMSR helper with exact faulting/resume RIP symbols for #GP recovery.
;------------------------------------------------------------------------------

    DEFAULT REL
    SECTION .text

global ASM_PFX(SafeReadMsr64Asm)
global ASM_PFX(gSafeRdmsrRip)
global ASM_PFX(gSafeRdmsrResumeRip)

;------------------------------------------------------------------------------
; UINT64
; EFIAPI
; SafeReadMsr64Asm (
;   IN UINT32  Index
;   );
;------------------------------------------------------------------------------
ASM_PFX(SafeReadMsr64Asm):
ASM_PFX(gSafeRdmsrRip):
    rdmsr
ASM_PFX(gSafeRdmsrResumeRip):
    shl     rdx, 0x20
    or      rax, rdx
    ret
