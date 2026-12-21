/** @file
  Pre-lock OC, Power (MSR 0x610), Ring/Uncore (MSR 0x620), FIVR OC Mailbox
  (MSR 0x150), and optional TBU for C612ModInitDxe.
**/

#include <PiDxe.h>
#include <Protocol/MpService.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <C612DxeInternal.h>

STATIC
VOID
CopyAsciiTrunc (
  OUT CHAR8        *Dst,
  IN  UINTN        DstSize,
  IN  CONST CHAR8  *Src
  )
{
  UINTN  Len;

  if (Dst == NULL || DstSize == 0U) {
    return;
  }
  if (Src == NULL) {
    Dst[0] = '\0';
    return;
  }

  Len = AsciiStrLen (Src);
  if (Len >= DstSize) {
    Len = DstSize - 1U;
  }
  CopyMem (Dst, Src, Len);
  Dst[Len] = '\0';
}

// Convert signed mV offset [-150, +150] into Haswell/Broadwell 11-bit signed
// S11.0.10 encoding (1 unit = 1000/1024 mV = 0.9765625 mV).
STATIC
UINT32
EncodeFivrOffsetS11 (
  IN INT16  OffsetMv
  )
{
  INT32  Scaled;

  if (OffsetMv >= 0) {
    Scaled = ((INT32)OffsetMv * 1024 + 500) / 1000;
  } else {
    Scaled = ((INT32)OffsetMv * 1024 - 500) / 1000;
  }
  if (Scaled > 1023) {
    Scaled = 1023;
  }
  if (Scaled < -1024) {
    Scaled = -1024;
  }

  return ((UINT32)Scaled) & 0x7FFU;
}

STATIC
INT16
DecodeFivrOffsetS11 (
  IN UINT32  Raw11
  )
{
  INT32  Signed11;

  Signed11 = (INT32)(Raw11 & 0x7FFU);
  if ((Signed11 & 0x400) != 0) {
    Signed11 |= ~0x7FF;
  }

  if (Signed11 >= 0) {
    return (INT16)((Signed11 * 1000 + 512) / 1024);
  }
  return (INT16)((Signed11 * 1000 - 512) / 1024);
}

STATIC
UINT32
EncodeFivrOverrideU12 (
  IN UINT16  OverrideMv
  )
{
  UINT32  Units;

  Units = ((UINT32)OverrideMv * 1024U + 500U) / 1000U;
  if (Units > 0xFFFU) {
    Units = 0xFFFU;
  }
  return Units;
}

STATIC
UINT16
DecodeFivrOverrideU12 (
  IN UINT32  Raw12
  )
{
  return (UINT16)(((Raw12 & 0xFFFU) * 1000U + 512U) / 1024U);
}

#if !C612_WITH_TBU
STATIC
#endif
BOOLEAN
OcMailboxTransact (
  IN  UINT8   Cmd,
  IN  UINT8   Domain,
  IN  UINT32  InData,
  OUT UINT32  *OutData,
  OUT UINT8   *CompletionCode
  )
{
  UINT64  Req;
  UINT64  Resp;
  UINTN   Iter;

  if (OutData != NULL) {
    *OutData = 0;
  }
  if (CompletionCode != NULL) {
    *CompletionCode = 0xFFU;
  }

  for (Iter = 0; Iter < 1000U; Iter++) {
    if (!C612HwReadMsr64 (MSR_OC_MAILBOX, &Resp)) return FALSE;
    if ((Resp & BIT63) == 0) break;
    CpuPause ();
  }
  if (Iter == 1000U) return FALSE;
  Req = BIT63 | ((UINT64)Domain << 40) | ((UINT64)Cmd << 32) | (UINT64)InData;
  if (!C612HwWriteMsr64 (MSR_OC_MAILBOX, Req)) {
    return FALSE;
  }

  Resp = BIT63;
  for (Iter = 0; Iter < 1000U; Iter++) {
    if (!C612HwReadMsr64 (MSR_OC_MAILBOX, &Resp)) {
      return FALSE;
    }
    if ((Resp & BIT63) == 0ULL) {
      break;
    }
  }

  if ((Resp & BIT63) != 0ULL) {
    return FALSE; // Timed out
  }

  if (OutData != NULL) {
    *OutData = (UINT32)(Resp & 0xFFFFFFFFULL);
  }
  if (CompletionCode != NULL) {
    *CompletionCode = (UINT8)((Resp >> 32) & 0xFFU);
  }
  return TRUE;
}

STATIC
VOID
ApplyPowerLimits (
  IN OUT C612_DXE_CTX           *Ctx,
  IN     CONST C612_OC_PROFILE  *Prof
  )
{
  UINT64  UnitMsr;
  UINT64  Cur;
  UINT64  Target;
  UINT64  Readback;
  UINT32  PowerUnitDiv;
  UINT32  RawPl1;
  UINT32  RawPl2;

  Ctx->Status.PowerLimitState = C612_STATE_UNKNOWN;
  if (Prof->Pl1Watts == 0U && Prof->Pl2Watts == 0U) {
    Ctx->Status.PowerLimitState = C612_STATE_VERIFIED;
    return;
  }

  if (!C612HwReadMsr64 (MSR_PKG_POWER_LIMIT, &Cur)) {
    Ctx->Status.PowerLimitState = C612_STATE_UNSUPPORTED;
    return;
  }
  Ctx->Status.Msr610Before = Cur;
  Ctx->Status.Msr610After  = Cur;

  // Respect hardware lock bit 63.
  if ((Cur & BIT63) != 0ULL) {
    Ctx->Status.PowerLimitState = C612_STATE_LOCKED;
    return;
  }

  if (!C612HwReadMsr64 (MSR_RAPL_POWER_UNIT, &UnitMsr)) {
    Ctx->Status.PowerLimitState = C612_STATE_UNSUPPORTED;
    return;
  }
  PowerUnitDiv = 1U << (UINT32)(UnitMsr & 0x0FU);
  if (Prof->Pl1Watts * PowerUnitDiv > 0x7FFFU || Prof->Pl2Watts * PowerUnitDiv > 0x7FFFU) {
    Ctx->Status.PowerLimitState = C612_STATE_LOCKED;
    return;
  }

  Target = Cur;
  if (Prof->Pl1Watts != 0U) {
    UINT16  ClampedPl1 = Prof->Pl1Watts;
    if (ClampedPl1 > C612_MAX_PL1_WATTS) {
      ClampedPl1 = C612_MAX_PL1_WATTS;
    }
    RawPl1 = ((UINT32)ClampedPl1 * PowerUnitDiv) & 0x7FFFU;
    Target = (Target & ~0x7FFFULL) | (UINT64)RawPl1 | BIT15;
  }
  if (Prof->Pl2Watts != 0U) {
    UINT16  ClampedPl2 = Prof->Pl2Watts;
    if (ClampedPl2 > C612_MAX_PL2_WATTS) {
      ClampedPl2 = C612_MAX_PL2_WATTS;
    }
    RawPl2 = ((UINT32)ClampedPl2 * PowerUnitDiv) & 0x7FFFU;
    Target = (Target & ~(0x7FFFULL << 32)) | ((UINT64)RawPl2 << 32) | BIT47;
  }

  if (!C612HwWriteMsr64 (MSR_PKG_POWER_LIMIT, Target)) {
    Ctx->Status.PowerLimitState = C612_STATE_LOCKED;
    return;
  }

  if (C612HwReadMsr64 (MSR_PKG_POWER_LIMIT, &Readback)) {
    Ctx->Status.Msr610After = Readback;
    if (Readback == Target) {
      Ctx->Status.PowerLimitState = C612_STATE_VERIFIED;
      // Record S3 replay: both native MEM_WRITE to PCU RAPL mirror (matching PpmInitialize)
      // and IA32 NVS MSR replay for MSR 0x610.
      C612S3QueueMsrWrite (Ctx, MSR_PKG_POWER_LIMIT, Target);
      return;
    }
  }

  Ctx->Status.PowerLimitState = C612_STATE_MISMATCH;
}

STATIC
VOID
ApplyRingRatios (
  IN OUT C612_DXE_CTX           *Ctx,
  IN     CONST C612_OC_PROFILE  *Prof
  )
{
  UINT64  Cur;
  UINT64  Target;
  UINT64  Readback;
  UINT8   MinRatio;
  UINT8   MaxRatio;

  Ctx->Status.RingRatioState = C612_STATE_UNKNOWN;
  if (Prof->ClrMinRatio == 0U && Prof->ClrMaxOcRatio == 0U) {
    Ctx->Status.RingRatioState = C612_STATE_VERIFIED;
    return;
  }

  if (!C612HwReadMsr64 (MSR_UNCORE_RATIO_LIMIT, &Cur)) {
    Ctx->Status.RingRatioState = C612_STATE_UNSUPPORTED;
    return;
  }
  Ctx->Status.Msr620Before = Cur;
  Ctx->Status.Msr620After  = Cur;

  MinRatio = (Prof->ClrMinRatio != 0U) ? Prof->ClrMinRatio : (UINT8)((Cur >> 8) & 0x7FU);
  MaxRatio = (Prof->ClrMaxOcRatio != 0U) ? Prof->ClrMaxOcRatio : (UINT8)(Cur & 0x7FU);
  if (MinRatio > MaxRatio) {
    MinRatio = MaxRatio;
  }

  Target = (Cur & ~0x7F7FULL) | ((UINT64)(MinRatio & 0x7FU) << 8) | (UINT64)(MaxRatio & 0x7FU);
  if (!C612HwWriteMsr64 (MSR_UNCORE_RATIO_LIMIT, Target)) {
    Ctx->Status.RingRatioState = C612_STATE_LOCKED;
    return;
  }

  if (C612HwReadMsr64 (MSR_UNCORE_RATIO_LIMIT, &Readback)) {
    Ctx->Status.Msr620After = Readback;
    if ((Readback & 0x7F7FULL) == (Target & 0x7F7FULL)) {
      Ctx->Status.RingRatioState = C612_STATE_VERIFIED;
      C612S3QueueMsrWrite (Ctx, MSR_UNCORE_RATIO_LIMIT, Target);
      return;
    }
  }

  Ctx->Status.RingRatioState = C612_STATE_MISMATCH;
}

STATIC
VOID
ApplyFivrOffsets (
  IN OUT C612_DXE_CTX           *Ctx,
  IN     CONST C612_OC_PROFILE  *Prof
  )
{
  CONST UINT8   Domains[4]   = { OC_DOMAIN_IA_CORE, OC_DOMAIN_RING_CLR, OC_DOMAIN_UNCORE_SA, OC_DOMAIN_ANALOG_IO };
  CONST INT16   Offsets[4]   = { Prof->CoreOffsetMv, Prof->ClrOffsetMv, Prof->UncoreOffsetMv, Prof->VccuOffsetMv };
  CONST UINT16  Overrides[4] = { Prof->CoreVoltOverrideMv, Prof->ClrVoltOverrideMv, 0U, 0U };
  UINTN         Idx;
  BOOLEAN       AnyRequested;
  BOOLEAN       AllVerified;
  UINT64        FlexMsr;

  AnyRequested = FALSE;
  AllVerified  = TRUE;

  for (Idx = 0; Idx < 4U; Idx++) {
    Ctx->Status.FivrDomains[Idx].Domain              = Domains[Idx];
    Ctx->Status.FivrDomains[Idx].RequestedOffsetMv   = Offsets[Idx];
    Ctx->Status.FivrDomains[Idx].RequestedOverrideMv = Overrides[Idx];
    if (Offsets[Idx] != 0 || Overrides[Idx] != 0U) {
      AnyRequested = TRUE;
    }
  }

  if (!AnyRequested) {
    Ctx->Status.FivrState = C612_STATE_VERIFIED;
    return;
  }

  // Check MSR 0x194[20] OC_LOCK before touching MSR 0x150.
  if (!C612HwReadMsr64 (MSR_FLEX_RATIO, &FlexMsr) || ((FlexMsr & BIT20) != 0ULL)) {
    Ctx->Status.FivrState = C612_STATE_LOCKED;
    return;
  }

  for (Idx = 0; Idx < 4U; Idx++) {
    UINT32  Payload;
    UINT32  ReadData;
    UINT8   Comp;
    INT16   OffMv;
    UINT16  OvrMv;
    INT16   RbOff;
    UINT16  RbOvr;

    OffMv = Offsets[Idx];
    OvrMv = Overrides[Idx];
    if (OffMv == 0 && OvrMv == 0U) {
      continue;
    }

    // Hard defense-in-depth clamps (also checked by C612ModConfigValidateProfile).
    if (OffMv < C612_MIN_FIVR_OFFSET_MV || OffMv > C612_MAX_FIVR_OFFSET_MV) {
      AllVerified = FALSE;
      continue;
    }
    if (Domains[Idx] == OC_DOMAIN_IA_CORE && OvrMv > C612_MAX_CORE_OVERRIDE_MV) {
      AllVerified = FALSE;
      continue;
    }
    if (Domains[Idx] == OC_DOMAIN_RING_CLR && OvrMv > C612_MAX_CLR_OVERRIDE_MV) {
      AllVerified = FALSE;
      continue;
    }

    // MSR 0x150 Voltage Target format:
    //   [31:21] = Signed 11-bit offset (S11.0.10)
    //   [20]    = Voltage Mode (0 = Adaptive, 1 = Override)
    //   [19:8]  = Unsigned 12-bit override target (U12.2.10) when Mode==1
    Payload = (EncodeFivrOffsetS11 (OffMv) << 21);
    if (Ctx->TurboActive && Domains[Idx] == OC_DOMAIN_IA_CORE) Payload |= Ctx->TurboRatio;
    if (OvrMv != 0U) {
      Payload |= BIT20 | (EncodeFivrOverrideU12 (OvrMv) << 8);
    }

    Comp     = 0xFFU;
    ReadData = 0U;
    if (!OcMailboxTransact (OC_MAILBOX_CMD_WRITE_VOLTAGE, Domains[Idx], Payload, &ReadData, &Comp)) {
      AllVerified = FALSE;
      continue;
    }

    Ctx->Status.FivrDomains[Idx].CompletionCode = Comp;
    if (Comp != 0U) {
      AllVerified = FALSE;
      continue;
    }
    Ctx->Status.FivrDomains[Idx].Applied = 1U;

    // Immediate readback verification via cmd 0x10.
    if (OcMailboxTransact (OC_MAILBOX_CMD_READ_VOLTAGE, Domains[Idx], 0U, &ReadData, &Comp) && Comp == 0U) {
      RbOff = DecodeFivrOffsetS11 ((ReadData >> 21) & 0x7FFU);
      RbOvr = ((ReadData & BIT20) != 0U) ? DecodeFivrOverrideU12 ((ReadData >> 8) & 0xFFFU) : 0U;
      Ctx->Status.FivrDomains[Idx].ReadbackOffsetMv   = RbOff;
      Ctx->Status.FivrDomains[Idx].ReadbackOverrideMv = RbOvr;

      if ((RbOff >= OffMv - 2 && RbOff <= OffMv + 2) &&
          (OvrMv == 0U || (RbOvr >= OvrMv - 2U && RbOvr <= OvrMv + 2U)))
      {
        Ctx->Status.FivrDomains[Idx].Verified = 1U;
        // Replay only verified voltage transactions.
        C612S3QueueMsrWrite (
          Ctx,
          MSR_OC_MAILBOX,
          BIT63 | ((UINT64)Domains[Idx] << 40) | ((UINT64)OC_MAILBOX_CMD_WRITE_VOLTAGE << 32) | (UINT64)Payload
          );
        if (Ctx->TurboActive) {
          C612S3QueueMsrWrite (Ctx, MSR_OC_MAILBOX, BIT63 | ((UINT64)Domains[Idx] << 40) |
                                ((UINT64)OC_MAILBOX_CMD_READ_VOLTAGE << 32));
        }
      } else {
        AllVerified = FALSE;
      }
    } else {
      AllVerified = FALSE;
    }
  }

  Ctx->Status.FivrState = AllVerified ? C612_STATE_VERIFIED : C612_STATE_MISMATCH;
}


typedef enum { InspectCpu, SaveFivr, ApplyPackage, RestorePackage } OC_ACTION;

typedef struct {
  C612_DXE_CTX *Ctx;
  UINTN Slot;
  OC_ACTION Action;
  UINT32 Signature;
  UINT64 Flex;
  UINT64 Power;
  UINT64 Ring;
  BOOLEAN Success;
} OC_JOB;

STATIC EFI_MP_SERVICES_PROTOCOL *mMp;
STATIC UINTN mBsp;

STATIC CONST UINT8 mDomains[] = {OC_DOMAIN_IA_CORE, OC_DOMAIN_RING_CLR, OC_DOMAIN_UNCORE_SA, OC_DOMAIN_ANALOG_IO};

STATIC UINT8 RequestedFivr (CONST C612_OC_PROFILE *P)
{
  return (UINT8)((P->CoreOffsetMv || P->CoreVoltOverrideMv ? BIT0 : 0) |
                 (P->ClrOffsetMv || P->ClrVoltOverrideMv ? BIT1 : 0) |
                 (P->UncoreOffsetMv ? BIT2 : 0) | (P->VccuOffsetMv ? BIT3 : 0));
}

STATIC BOOLEAN RestoreRegister (UINT32 Register, UINT64 Original)
{
  UINT64 Current;
  if (C612HwReadMsr64 (Register, &Current) && Current == Original) return TRUE;
  return (BOOLEAN)(C612HwWriteMsr64 (Register, Original) &&
    C612HwReadMsr64 (Register, &Current) && Current == Original);
}

STATIC VOID EFIAPI VisitCpu (VOID *Argument)
{
  OC_JOB *Job = Argument;
  C612_DXE_CTX *Ctx = Job->Ctx;
  C612_OC_PACKAGE *P = &Ctx->Packages[Job->Slot];
  CONST C612_OC_PROFILE *Prof = &Ctx->ModConfig.ActiveSettings;
  UINT64 Units, Mailbox;
  UINT32 Data;
  UINT8 Code;
  BOOLEAN Ready;

#if C612_OVMF_MOCK_BUILD
  C612MockSelectPackage (Job->Slot);
  Job->Signature = Ctx->Caps.CpuSignature;
  if (Job->Slot == 1 && Ctx->PackageCase == MockPackageMixed) Job->Signature = C612_CPUID_BROADWELL_EP_V4;
#else
  AsmCpuid (1, &Job->Signature, NULL, NULL, NULL);
#endif
  Job->Success = FALSE;
  switch (Job->Action) {
    case InspectCpu:
      if (Job->Signature != C612_CPUID_HASWELL_EP_V3 && Job->Signature != C612_CPUID_BROADWELL_EP_V4) break;
      if (!C612HwReadMsr64 (MSR_FLEX_RATIO, &Job->Flex) ||
          !C612HwReadMsr64 (MSR_PKG_POWER_LIMIT, &Job->Power)) break;
      if (Prof->Pl1Watts || Prof->Pl2Watts) {
        if (!C612HwReadMsr64 (MSR_RAPL_POWER_UNIT, &Units) ||
            ((UINT32)Prof->Pl1Watts << (Units & 15U)) > 0x7FFF ||
            ((UINT32)Prof->Pl2Watts << (Units & 15U)) > 0x7FFF) break;
      }
      if (Prof->ClrMinRatio || Prof->ClrMaxOcRatio) {
        if (!C612HwReadMsr64 (MSR_UNCORE_RATIO_LIMIT, &Job->Ring) ||
            (Prof->ClrMinRatio && Prof->ClrMaxOcRatio && Prof->ClrMinRatio > Prof->ClrMaxOcRatio)) break;
      }
      if (RequestedFivr (Prof) && (!C612HwReadMsr64 (MSR_OC_MAILBOX, &Mailbox) || (Mailbox & BIT63))) break;
      Job->Success = TRUE;
      break;

    case SaveFivr:
      Job->Success = TRUE;
      for (UINTN Index = 0; Index < ARRAY_SIZE (mDomains); ++Index) {
        if (!(RequestedFivr (Prof) & (1U << Index))) continue;
        if (!OcMailboxTransact (OC_MAILBOX_CMD_READ_VOLTAGE, mDomains[Index], 0, &P->FivrBefore[Index], &Code) || Code) {
          Job->Success = FALSE;
          break;
        }
      }
      break;

    case ApplyPackage:
      P->PowerChanged = (BOOLEAN)(Prof->Pl1Watts || Prof->Pl2Watts);
      ApplyPowerLimits (Ctx, Prof);
      P->PowerAfter = Ctx->Status.Msr610After;
      if (Ctx->Status.PowerLimitState != C612_STATE_VERIFIED) break;
      P->RingChanged = (BOOLEAN)(Prof->ClrMinRatio || Prof->ClrMaxOcRatio);
      ApplyRingRatios (Ctx, Prof);
      if (Ctx->Status.RingRatioState != C612_STATE_VERIFIED) break;
      ZeroMem (Ctx->Status.FivrDomains, sizeof (Ctx->Status.FivrDomains));
      P->FivrPrepared = RequestedFivr (Prof);
      ApplyFivrOffsets (Ctx, Prof);
      Job->Success = (BOOLEAN)(Ctx->Status.FivrState == C612_STATE_VERIFIED);
      break;

    case RestorePackage:
      Ready = TRUE;
      for (UINTN Index = 0; Index < ARRAY_SIZE (mDomains); ++Index) {
        if (!(P->FivrPrepared & (1U << Index))) continue;
        if (!OcMailboxTransact (OC_MAILBOX_CMD_WRITE_VOLTAGE, mDomains[Index], P->FivrBefore[Index], &Data, &Code) ||
            Code || !OcMailboxTransact (OC_MAILBOX_CMD_READ_VOLTAGE, mDomains[Index], 0, &Data, &Code) ||
            Code || Data != P->FivrBefore[Index]) Ready = FALSE;
      }
      if (P->RingChanged && !RestoreRegister (MSR_UNCORE_RATIO_LIMIT, P->RingBefore)) Ready = FALSE;
      if (P->PowerChanged && !RestoreRegister (MSR_PKG_POWER_LIMIT, P->PowerBefore)) Ready = FALSE;
      Job->Success = Ready;
      break;
  }
#if C612_OVMF_MOCK_BUILD
  C612MockSelectPackage (0);
#endif
}

STATIC BOOLEAN Dispatch (OC_JOB *Job, UINTN Processor)
{
  Job->Success = FALSE;
  if (Processor == mBsp) VisitCpu (Job);
  else if (EFI_ERROR (mMp->StartupThisAP (mMp, VisitCpu, Processor, NULL, 0, Job, NULL))) return FALSE;
  return Job->Success;
}

STATIC BOOLEAN ResolveRapl (C612_DXE_CTX *Ctx, C612_OC_PACKAGE *Package)
{
#if C612_OVMF_MOCK_BUILD
  (VOID)Ctx;
  // Synthetic PCU buses intentionally reverse numeric order relative to socket IDs.
  Package->RaplAddress = 0x80000000ULL + LShiftU64 (Package->Id == 0 ? 0xFFU : 0x7FU, 20) +
                         LShiftU64 (30, 15) + 0xE8;
  return TRUE;
#else
  // CpuCsrAccess entry 0 (no This), as called by A34 PpmInitialize:0x28B8.
  typedef UINT64 (EFIAPI *GET_CSR_ADDRESS)(UINT8 Socket, UINT8 Channel, UINT32 Register, UINT8 *Width);
  EFI_GUID Guid = {0x0067835F,0x9A50,0x433A,{0x8C,0xBB,0x85,0x20,0x78,0x19,0x78,0x14}};
  GET_CSR_ADDRESS *Csr;
  UINT64 Low, High;
  UINT8 Width = 4;
  if (!Ctx->Caps.IsNativeDellC612A34 ||
      EFI_ERROR (gBS->LocateProtocol (&Guid, NULL, (VOID **)&Csr)) || Csr == NULL || *Csr == NULL) return FALSE;
  Low = (*Csr)((UINT8)Package->Id, 0, 0x0A0040E8, &Width);
  if (Width != 4 || (Low & 0xFFF) != 0xE8 || Low >= MAX_UINT32 || Low < SIZE_256MB) return FALSE;
  High = (*Csr)((UINT8)Package->Id, 0, 0x0A0040EC, &Width);
  if (Width != 4 || High != Low + 4) return FALSE;
  Package->RaplAddress = Low;
  return TRUE;
#endif
}

STATIC BOOLEAN Reject (C612_DXE_CTX *Ctx, CONST CHAR8 *Reason)
{
  Ctx->Status.ProfileValid = FALSE;
  Ctx->Status.ApplyCustomActions = FALSE;
  Ctx->Status.PowerLimitState = C612_STATE_LOCKED;
  Ctx->Status.RingRatioState = C612_STATE_LOCKED;
  Ctx->Status.FivrState = C612_STATE_LOCKED;
  Ctx->Status.TbuV3State = C612_STATE_LOCKED;
  CopyAsciiTrunc (Ctx->Status.ProfileRejectReason, sizeof (Ctx->Status.ProfileRejectReason), Reason);
  return FALSE;
}

BOOLEAN C612OcPreflight (C612_DXE_CTX *Ctx)
{
  UINTN Count, Enabled, Seen = 0;
  EFI_PROCESSOR_INFORMATION Info;
  OC_JOB Job;
  CONST CHAR8 *Reason = NULL;
  CONST C612_OC_PROFILE *Prof = &Ctx->ModConfig.ActiveSettings;
  C612_PACKAGE_POLICY Policy;
#if C612_OVMF_MOCK_BUILD
  EFI_GUID Guid = C612_MOCK_PACKAGE_GUID;
  CONST C612_MOCK_PACKAGE_CASE *Case;
  if (!EFI_ERROR (gBS->LocateProtocol (&Guid, NULL, (VOID **)&Case)) && Case != NULL) Ctx->PackageCase = *Case;
#endif
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&mMp)) ||
      EFI_ERROR (mMp->GetNumberOfProcessors (mMp, &Count, &Enabled)) || Count > 4096 ||
      EFI_ERROR (mMp->WhoAmI (mMp, &mBsp))) return Reject (Ctx, "MP Services unavailable");
  ZeroMem (&Job, sizeof (Job));
  Job.Ctx = Ctx;
  Job.Action = InspectCpu;
  for (UINTN Cpu = 0; Cpu < Count; ++Cpu) {
    UINTN Slot;
    C612_OC_PACKAGE *P;
    C612_PACKAGE_CAPS *Caps;
    C612_HW_CAPS CpuCaps;
    C612_CPU_ARCHETYPE Arch;
    if (EFI_ERROR (mMp->GetProcessorInfo (mMp, Cpu, &Info))) return Reject (Ctx, "CPU topology incomplete");
    if (!(Info.StatusFlag & PROCESSOR_ENABLED_BIT)) continue;
    ++Seen;
    for (Slot = 0; Slot < Ctx->Caps.PackageCount && Ctx->Packages[Slot].Id != Info.Location.Package; ++Slot) {}
    if (Slot >= C612_BOARD_MAX_PACKAGES) return Reject (Ctx, "Unsupported package count");
    Job.Slot = Slot;
    if (!Dispatch (&Job, Cpu)) return Reject (Ctx, "Package readback or requested range unavailable");
    P = &Ctx->Packages[Slot];
    Caps = &Ctx->Caps.Packages[Slot];
    ZeroMem (&CpuCaps, sizeof (CpuCaps));
    CpuCaps.CpuSignature = Job.Signature;
    CpuCaps.MsrFlexRatio = Job.Flex;
    CpuCaps.MsrFlexRatioValid = TRUE;
    Arch = C612ClassifyCpu (&CpuCaps);
    if (!P->Present) {
      P->Present = TRUE;
      P->Representative = Cpu;
      P->Id = Info.Location.Package;
      P->PowerBefore = Job.Power;
      P->RingBefore = Job.Ring;
      Caps->CpuSignature = Job.Signature;
      Caps->Archetype = Arch;
      Caps->LocksValid = TRUE;
      ++Ctx->Caps.PackageCount;
    } else if (Caps->CpuSignature != Job.Signature || Caps->Archetype != Arch ||
               P->PowerBefore != Job.Power || P->RingBefore != Job.Ring) {
      return Reject (Ctx, "Inconsistent CPU or register reads within package");
    }
    Caps->OcLocked |= (BOOLEAN)((Job.Flex & BIT20) != 0);
    Caps->PowerLocked |= (BOOLEAN)((Job.Power & BIT63) != 0);
  }
  Ctx->Status.PackageCount = Ctx->Caps.PackageCount;
  C612EvaluatePackages (&Ctx->Caps, &Policy);
  if (Seen != Enabled || !Policy.TopologyValid || !Policy.LocksValid || Policy.MixedCpu ||
      (Ctx->Caps.PackageCount > 1 && (Policy.AnyOcLocked || Policy.AnyPowerLocked))) {
    return Reject (Ctx, "Package topology, CPU compatibility or locks disagree");
  }
  if (EFI_ERROR (C612ModConfigValidateProfile (Prof, &Ctx->Caps, &Reason))) {
    return Reject (Ctx, Reason != NULL ? Reason : "Profile rejected");
  }
  if (Prof->Pl1Watts || Prof->Pl2Watts) {
    for (UINTN Slot = 0; Slot < Ctx->Caps.PackageCount; ++Slot) {
      if (!ResolveRapl (Ctx, &Ctx->Packages[Slot]) ||
          (Slot != 0 && Ctx->Packages[Slot].RaplAddress == Ctx->Packages[0].RaplAddress)) {
        return Reject (Ctx, "Unique PCU RAPL addresses required");
      }
    }
  }
  return TRUE;
}

VOID C612OcEngineApply (IN OUT C612_DXE_CTX *Ctx)
{
  OC_JOB Job;
  UINTN Slot;
  ZeroMem (&Job, sizeof (Job));
  Job.Ctx = Ctx;
  Job.Action = SaveFivr;
  for (Slot = 0; Slot < Ctx->Caps.PackageCount; ++Slot) {
    Job.Slot = Slot;
    if (!Dispatch (&Job, Ctx->Packages[Slot].Representative)) {
      Reject (Ctx, "FIVR snapshot failed before applying targets");
      C612S3DiscardMsrs ();
      return;
    }
  }
  Job.Action = ApplyPackage;
  for (Slot = 0; Slot < Ctx->Caps.PackageCount; ++Slot) {
    Job.Slot = Slot;
    if (!Dispatch (&Job, Ctx->Packages[Slot].Representative)) {
      BOOLEAN Restored = TRUE;
      Job.Action = RestorePackage;
      do {
        Job.Slot = Slot;
        if (!Dispatch (&Job, Ctx->Packages[Slot].Representative)) Restored = FALSE;
      } while (Slot-- != 0);
      Ctx->Status.PackageRollbackVerified = Restored;
      C612S3DiscardMsrs ();
      Reject (Ctx, Restored ? "Package apply failed; original targets restored" :
                              "Package apply failed; recovery could not be verified");
      Ctx->Status.ApplyCustomActions = FALSE;
      return;
    }
  }
  Ctx->Status.ProfileValid = TRUE;
  CopyAsciiTrunc (Ctx->Status.ProfileRejectReason, sizeof (Ctx->Status.ProfileRejectReason), "OK");
  C612S3RecordInfoMarker (Ctx, "C612MOD-P4V1");
  for (Slot = 0; Slot < Ctx->Caps.PackageCount; ++Slot) {
    CONST C612_OC_PACKAGE *P = &Ctx->Packages[Slot];
    if (!P->PowerChanged) continue;
    C612S3RecordMemWrite32 (Ctx, P->RaplAddress, (UINT32)P->PowerAfter);
    C612S3RecordMemWrite32 (Ctx, P->RaplAddress + 4, (UINT32)RShiftU64 (P->PowerAfter, 32));
  }
#if !C612_WITH_TBU
  Ctx->Status.TbuV3State = C612_STATE_UNSUPPORTED;
  CopyAsciiTrunc (Ctx->Status.TbuReason, sizeof (Ctx->Status.TbuReason), "Disabled in NoTBU");
#endif
}
