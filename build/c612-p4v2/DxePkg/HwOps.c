/** @file
  Hardware capability detection, #GP-safe MSR access, compile+runtime hardware
  safety gate, and OVMF mock MSR shadow model for C612ModInitDxe.
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/Cpu.h>
#include <C612DxeInternal.h>

extern UINT64 EFIAPI SafeReadMsr64Asm (IN UINT32 Index);
extern VOID   EFIAPI SafeWriteMsr64Asm (IN UINT32 Index, IN UINT64 Value);
extern UINT8  gSafeRdmsrRip[];
extern UINT8  gSafeRdmsrResumeRip[];
extern UINT8  gSafeWrmsrRip[];
extern UINT8  gSafeWrmsrResumeRip[];

STATIC EFI_CPU_ARCH_PROTOCOL  *mCpuArch     = NULL;
STATIC volatile BOOLEAN       mGpHandlerOn  = FALSE;
STATIC volatile BOOLEAN       mGpFaulted    = FALSE;

#if C612_OVMF_MOCK_BUILD != 0
// Synthetic Haswell-EP / Broadwell-EP MSR & OC Mailbox state for OVMF mock builds.
STATIC BOOLEAN  mMockMsrInit         = FALSE;
STATIC UINT64   mMockMsr8B           = 0x0000003900000000ULL;
VOID ResetMockSignature (UINT32 Rev) { mMockMsr8B = (UINT64)Rev << 32; }
STATIC UINT64   mMockMsrCE           = 0x0000000030001A00ULL; // Base=26x, turbo ratio prog bit 28
STATIC UINT64   mMockMsr194          = 0x0000000000000000ULL;
STATIC UINT64   mMockMsr1AD          = 0x2020202022242628ULL;
STATIC UINT64   mMockMsr1AF = 0;
STATIC UINT64   mMockMsr1AE          = 0x2020202020202020ULL;
STATIC UINT64   mMockMsr606          = 0x00000000000A0E03ULL; // PowerUnit = 1/8 W (bits 3:0 = 3)
typedef struct {
  UINT64 Power, Ring, Mailbox;
  UINT32 Fivr[8];
} C612_SHADOW_PACKAGE;
STATIC C612_SHADOW_PACKAGE mShadow[2];
STATIC UINTN mShadowIndex;
#define mMockMsr610 mShadow[mShadowIndex].Power
#define mMockMsr620 mShadow[mShadowIndex].Ring
#define mMockMsr150Last mShadow[mShadowIndex].Mailbox
#define mMockFivrData mShadow[mShadowIndex].Fivr

STATIC
VOID
InitMockMsrs (
  VOID
  )
{
  if (mMockMsrInit) {
    return;
  }

  mMockMsrInit = TRUE;
  ZeroMem (mMockFivrData, sizeof (mMockFivrData));

 #if C612_TEST_PROFILE == 1
  // Locked Broadwell-EP v4 (E5-2680 v4 style): OC_BINS=0, OC_LOCK=0
  mMockMsr8B  = 0x0B00003E00000000ULL;
  mMockMsrCE  = 0x0000000020001800ULL; // Base=24x
  mMockMsr194 = 0x0000000000000000ULL; // Locked silicon (OC_BINS=0)
  mMockMsr610 = 0x00008480000083C0ULL; // PL1=120W, PL2=144W, unlocked
  mMockMsr620 = 0x0000000000000C1BULL; // Min=12x, Max=27x
 #elif C612_TEST_PROFILE == 2
  // Locked Haswell-EP v3 (E5-2678 v3 style): OC_BINS=0, OC_LOCK=0 (C75=1 unlocked for FIVR/TBU test)
  mMockMsr8B  = C612_WITH_TBU == 1 ? 0 : 0x0000003900000000ULL;
  mMockMsrCE  = 0x0000000020001900ULL; // Base=25x
  mMockMsr194 = 0x0000000000000000ULL;
  mMockMsr610 = 0x00008480000083C0ULL;
  mMockMsr620 = 0x0000000000000C1EULL;
 #else
  // Unlocked Haswell-EP v3 (E5-1650 v3 style): OC_BINS=7, OC_LOCK=0
  mMockMsr8B  = 0x0000004300000000ULL;
  mMockMsrCE  = 0x0000000030002300ULL; // Base=35x, PRG_TURBO_RATIO=1
  mMockMsr194 = 0x00000000000E0000ULL; // OC_BINS=7 (bits 19:17), OC_LOCK=0
  mMockMsr610 = 0x0000854000008460ULL; // PL1=140W (0x460), PL2=168W (0x540), unlocked
  mMockMsr620 = 0x0000000000000C23ULL; // Min=12x, Max=35x
 #endif
  mShadow[1] = mShadow[0];
}

VOID C612MockSelectPackage (UINTN Slot)
{
  InitMockMsrs ();
  mShadowIndex = Slot;
}

#endif

STATIC
VOID
EFIAPI
C612GpExceptionHandler (
  IN     EFI_EXCEPTION_TYPE  InterruptType,
  IN OUT EFI_SYSTEM_CONTEXT  SystemContext
  )
{
  UINTN  Rip;

  if (InterruptType != EXCEPT_X64_GP_FAULT || SystemContext.SystemContextX64 == NULL) {
    return;
  }

  Rip = (UINTN)SystemContext.SystemContextX64->Rip;
  if (Rip == (UINTN)gSafeRdmsrRip) {
    mGpFaulted                         = TRUE;
    SystemContext.SystemContextX64->Rax = 0;
    SystemContext.SystemContextX64->Rdx = 0;
    SystemContext.SystemContextX64->Rip = (UINTN)gSafeRdmsrResumeRip;
  } else if (Rip == (UINTN)gSafeWrmsrRip) {
    mGpFaulted                         = TRUE;
    SystemContext.SystemContextX64->Rip = (UINTN)gSafeWrmsrResumeRip;
  }
}

STATIC
VOID
EnsureGpHandler (
  VOID
  )
{
  EFI_STATUS  Status;

  if (mGpHandlerOn || gBS == NULL) {
    return;
  }

  Status = gBS->LocateProtocol (&gEfiCpuArchProtocolGuid, NULL, (VOID **)&mCpuArch);
  if (EFI_ERROR (Status) || mCpuArch == NULL) {
    return;
  }

  Status = mCpuArch->RegisterInterruptHandler (mCpuArch, EXCEPT_X64_GP_FAULT, C612GpExceptionHandler);
  if (!EFI_ERROR (Status)) {
    mGpHandlerOn = TRUE;
  }
}

VOID
C612ReleaseGpHandler (VOID)
{
  if (mGpHandlerOn && !EFI_ERROR (mCpuArch->RegisterInterruptHandler (mCpuArch, EXCEPT_X64_GP_FAULT, NULL))) {
    mGpHandlerOn = FALSE;
  }
}

STATIC
BOOLEAN
RealSafeReadMsr64 (
  IN  UINT32  MsrIndex,
  OUT UINT64  *Value
  )
{
  UINT64  Val;

  if (Value == NULL) {
    return FALSE;
  }

  *Value = 0;
  EnsureGpHandler ();
  if (!mGpHandlerOn) {
    return FALSE;
  }

  mGpFaulted = FALSE;
  Val        = SafeReadMsr64Asm (MsrIndex);
  if (mGpFaulted) {
    *Value = 0;
    return FALSE;
  }

  *Value = Val;
  return TRUE;
}

STATIC
BOOLEAN
RealSafeWriteMsr64 (
  IN UINT32  MsrIndex,
  IN UINT64  Value
  )
{
  EnsureGpHandler ();
  if (!mGpHandlerOn) {
    return FALSE;
  }

  mGpFaulted = FALSE;
  SafeWriteMsr64Asm (MsrIndex, Value);
  return (BOOLEAN)(!mGpFaulted);
}

STATIC
BOOLEAN
DetectQemuTcgHypervisor (
  OUT BOOLEAN  *IsVirtualized
  )
{
  UINT32  Eax;
  UINT32  Ebx;
  UINT32  Ecx;
  UINT32  Edx;
  CHAR8   Sig[13];

  Eax = 0;
  Ebx = 0;
  Ecx = 0;
  Edx = 0;
  AsmCpuid (1, &Eax, &Ebx, &Ecx, &Edx);
  if (IsVirtualized != NULL) {
    *IsVirtualized = (BOOLEAN)((Ecx & BIT31) != 0U);
  }
  if ((Ecx & BIT31) == 0U) {
    return FALSE;
  }

  AsmCpuid (0x40000000U, &Eax, &Ebx, &Ecx, &Edx);
  CopyMem (&Sig[0], &Ebx, 4);
  CopyMem (&Sig[4], &Ecx, 4);
  CopyMem (&Sig[8], &Edx, 4);
  Sig[12] = '\0';

  return (BOOLEAN)(AsciiStrCmp (Sig, "TCGTCGTCGTCG") == 0);
}

BOOLEAN
C612DxeCanApplyHardware (
  IN  CONST C612_HW_CAPS  *Caps,
  OUT CONST CHAR8          **BlockReason OPTIONAL
  )
{
  if (Caps == NULL) {
    if (BlockReason != NULL) {
      *BlockReason = "Blocked: NULL hardware capability snapshot";
    }
    return FALSE;
  }

 #if C612_ALLOW_REAL_HW_APPLY != 0
  if (C612CanWriteNvram (Caps, NULL)) {
    if (BlockReason != NULL) {
      *BlockReason = "Allowed by native A34 runtime checks";
    }
    return TRUE;
  }
  if (BlockReason != NULL) {
    *BlockReason = "Blocked: platform not validated as physical C612 A34";
  }
  return FALSE;
 #elif C612_OVMF_MOCK_BUILD != 0
  if (Caps->IsQemuTcgTestVm) {
    if (BlockReason != NULL) {
      *BlockReason = "Allowed (OVMF QEMU TCG mock build)";
    }
    return TRUE;
  }
  if (BlockReason != NULL) {
    *BlockReason = "Blocked: OVMF mock build refused outside QEMU TCG VM";
  }
  return FALSE;
 #else
  if (BlockReason != NULL) {
    *BlockReason = "Blocked: C612_ALLOW_REAL_HW_APPLY==0 (production safety gate)";
  }
  return FALSE;
 #endif
}

BOOLEAN
C612HwReadMsr64 (
  IN  UINT32  MsrIndex,
  OUT UINT64  *Value
  )
{
  if (Value == NULL) {
    return FALSE;
  }

 #if C612_OVMF_MOCK_BUILD != 0
  InitMockMsrs ();
  switch (MsrIndex) {
    case MSR_IA32_BIOS_SIGN_ID:
      *Value = mMockMsr8B;
      return TRUE;
    case MSR_PLATFORM_INFO:
      *Value = mMockMsrCE;
      return TRUE;
    case MSR_FLEX_RATIO:
      *Value = mMockMsr194;
      if (mShadowIndex == 1 && gDxeCtx.PackageCase == MockPackageLocked) *Value |= BIT20;
      return TRUE;
    case MSR_TURBO_RATIO_LIMIT:
      *Value = mMockMsr1AD;
      return TRUE;
    case 0x1AF: *Value = mMockMsr1AF; return TRUE;
    case MSR_TURBO_RATIO_LIMIT1:
      *Value = mMockMsr1AE;
      return TRUE;
    case MSR_RAPL_POWER_UNIT:
      *Value = mMockMsr606;
      return TRUE;
    case MSR_PKG_POWER_LIMIT:
      *Value = mMockMsr610;
      return TRUE;
    case MSR_UNCORE_RATIO_LIMIT:
      *Value = mMockMsr620;
      return TRUE;
    case MSR_OC_MAILBOX:
      *Value = mMockMsr150Last;
      return TRUE;
    default:
      *Value = 0;
      return FALSE;
  }
 #else
  return RealSafeReadMsr64 (MsrIndex, Value);
 #endif
}

BOOLEAN
C612HwWriteMsr64 (
  IN UINT32  MsrIndex,
  IN UINT64  Value
  )
{
  // Defense-in-depth: never execute any MSR write if safety gate is closed.
  if (!C612DxeCanApplyHardware (&gDxeCtx.Caps, NULL)) {
    return FALSE;
  }

 #if C612_OVMF_MOCK_BUILD != 0
  InitMockMsrs ();
  gDxeCtx.Status.HwWriteCount++;
  switch (MsrIndex) {
#if C612_WITH_TBU
    case 0x79:
      if (!Value || (Value & 15)) return FALSE;
      ResetMockSignature (ReadUnaligned32 ((UINT32 *)(UINTN)(Value - 0x2C)));
      return TRUE;
    case 0x1AD: mMockMsr1AD = Value; return TRUE;
    case 0x1AE: mMockMsr1AE = Value; return TRUE;
    case 0x1AF: mMockMsr1AF = Value; return TRUE;
#endif
    case MSR_PKG_POWER_LIMIT:
      if (mShadowIndex == 1 && gDxeCtx.PackageCase == MockPackageFails &&
          mMockMsr610 != Value) return FALSE;
      if ((mMockMsr610 & BIT63) != 0ULL) {
        return FALSE; // Hardware locked
      }
      mMockMsr610 = Value;
      return TRUE;
    case MSR_UNCORE_RATIO_LIMIT:
      mMockMsr620 = Value;
      return TRUE;
    case MSR_OC_MAILBOX:
    {
      UINT8   Cmd    = (UINT8)((Value >> 32) & 0xFFU);
      UINT8   Domain = (UINT8)((Value >> 40) & 0xFFU);
      UINT32  Data   = (UINT32)(Value & 0xFFFFFFFFU);

      if ((mMockMsr194 & BIT20) != 0ULL) {
        // OC_LOCK set -> mailbox returns completion error 0x01 (OC locked)
        mMockMsr150Last = ((UINT64)0x01ULL << 32);
        return TRUE;
      }
      if (Domain >= 8U) {
        mMockMsr150Last = ((UINT64)0x02ULL << 32); // Invalid domain
        return TRUE;
      }
      if (Cmd == 1 && Domain == 0) { mMockMsr150Last = 40; return TRUE; }
      if (Cmd == OC_MAILBOX_CMD_WRITE_VOLTAGE) {
        mMockFivrData[Domain] = Data;
        mMockMsr150Last       = (UINT64)Data; // Run/busy cleared, completion=0
        return TRUE;
      } else if (Cmd == OC_MAILBOX_CMD_READ_VOLTAGE) {
        mMockMsr150Last = (UINT64)mMockFivrData[Domain]; // Run/busy cleared, completion=0
        return TRUE;
      }
      mMockMsr150Last = ((UINT64)0x03ULL << 32); // Unsupported command
      return TRUE;
    }
    default:
      return FALSE;
  }
 #else
  gDxeCtx.Status.HwWriteCount++;
  return RealSafeWriteMsr64 (MsrIndex, Value);
 #endif
}

VOID
C612HwInitAndDetect (
  OUT C612_HW_CAPS  *Caps,
  OUT UINT32         *MicrocodeRev
  )
{
  UINT32   Eax;
  UINT32   Ebx;
  UINT32   Ecx;
  UINT32   Edx;
  UINT64   Val;
  BOOLEAN  IsVirt;

  ZeroMem (Caps, sizeof (*Caps));
  if (MicrocodeRev != NULL) {
    *MicrocodeRev = 0;
  }

  IsVirt                = FALSE;
  Caps->IsQemuTcgTestVm = DetectQemuTcgHypervisor (&IsVirt);
  Caps->IsVirtualized   = IsVirt;

  Eax = 0;
  Ebx = 0;
  Ecx = 0;
  Edx = 0;
  AsmCpuid (1, &Eax, &Ebx, &Ecx, &Edx);
  Caps->CpuSignature = Eax;

 #if C612_OVMF_MOCK_BUILD != 0
  InitMockMsrs ();
  Caps->IsXeonSku              = TRUE;
  Caps->IsNativeDellC612A34   = FALSE;
  Caps->LiveHardwareValidated  = FALSE;
  Caps->PreDxeRecoveryVerified = FALSE;
  Caps->Mem64ApertureActive    = TRUE;
  #if C612_TEST_PROFILE == 1
  Caps->CpuSignature = C612_CPUID_BROADWELL_EP_V4;
  Caps->PackageCores = 14;
  Caps->EccCapable   = TRUE;
  Caps->EccActive    = TRUE;
  #elif C612_TEST_PROFILE == 2
  Caps->CpuSignature = C612_CPUID_HASWELL_EP_V3;
  Caps->PackageCores = 12;
  Caps->EccCapable   = TRUE;
  Caps->EccActive    = TRUE;
  #else
  Caps->CpuSignature = C612_CPUID_HASWELL_EP_V3;
  Caps->PackageCores = 6;
  Caps->EccCapable   = TRUE;
  Caps->EccActive    = TRUE;
  #endif
 #else
  Caps->IsXeonSku              = TRUE;
  Caps->IsNativeDellC612A34   = FALSE;
  Caps->LiveHardwareValidated  = FALSE;
  Caps->PreDxeRecoveryVerified = FALSE;
  Caps->IsNativeDellC612A34 = C612NativeBoard ();
  if (!Caps->IsNativeDellC612A34) return;
  Caps->PackageCores           = (UINT8)((Ebx >> 16) & 0xFFU);
 #endif

  if (C612HwReadMsr64 (MSR_IA32_BIOS_SIGN_ID, &Val) && MicrocodeRev != NULL) {
    *MicrocodeRev = (UINT32)(Val >> 32);
  }
  if (C612HwReadMsr64 (MSR_FLEX_RATIO, &Val)) {
    Caps->MsrFlexRatioValid = TRUE;
    Caps->MsrFlexRatio      = Val;
  }
  if (C612HwReadMsr64 (MSR_PLATFORM_INFO, &Val)) {
    Caps->MsrPlatformInfoValid = TRUE;
    Caps->MsrPlatformInfo      = Val;
  }
  if (C612HwReadMsr64 (MSR_TURBO_RATIO_LIMIT, &Val)) {
    Caps->MsrTurboRatioLimitValid = TRUE;
    Caps->MsrTurboRatioLimit      = Val;
  }
  if (C612HwReadMsr64 (MSR_PKG_POWER_LIMIT, &Val)) {
    Caps->MsrPkgPowerLimitValid = TRUE;
    Caps->MsrPkgPowerLimit      = Val;
  }
  if (C612HwReadMsr64 (MSR_UNCORE_RATIO_LIMIT, &Val)) {
    Caps->MsrUncoreRatioLimitValid = TRUE;
    Caps->MsrUncoreRatioLimit      = Val;
  }

  // Read-only PCIe ExtCap 0x0015 probe so Caps->ReBarDeviceDetected is accurate
  // before C612ModConfigValidateProfile() runs.
  C612ReBarProbeReadOnly (Caps);
}
