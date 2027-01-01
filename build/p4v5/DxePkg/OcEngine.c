/** @file
  Pre-lock OC, Unlocked Turbo Ratio Limits (MSR 0x1AD/0x1AE/0x1AF/0x1AC),
  Power (MSR 0x610 + dynamic PCU RAPL MMIO), VR Current (MSR 0x601),
  Ring/Uncore (MSR 0x620), FIVR OC Mailbox (MSR 0x150 Cmd 0x10/0x11),
  SVID VCCIN override (MSR 0x150 Cmd 0x12/0x13), and optional TBU for
  T5810ModInitDxe.
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <T5810DxeInternal.h>

STATIC BOOLEAN  mRaplS3Recorded = FALSE;
STATIC UINT64   mRaplS3LastVal  = 0ULL;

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

// Convert the validated signed mV offset into Haswell/Broadwell 11-bit signed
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
  return ((UINT32)OverrideMv * 1024U + 500U) / 1000U;
}

STATIC
UINT16
DecodeFivrOverrideU12 (
  IN UINT32  Raw12
  )
{
  return (UINT16)(((Raw12 & 0xFFFU) * 1000U + 512U) / 1024U);
}

#if !T5810_WITH_TBU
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
    if (!T5810HwReadMsr64 (MSR_OC_MAILBOX, &Resp)) {
      return FALSE;
    }
    if ((Resp & BIT63) == 0ULL) {
      break;
    }
    CpuPause ();
  }
  if (Iter == 1000U) {
    return FALSE;
  }
  Req = BIT63 | ((UINT64)Domain << 40) | ((UINT64)Cmd << 32) | (UINT64)InData;
  if (!T5810HwWriteMsr64 (MSR_OC_MAILBOX, Req)) {
    return FALSE;
  }

  Resp = BIT63;
  for (Iter = 0; Iter < 1000U; Iter++) {
    if (!T5810HwReadMsr64 (MSR_OC_MAILBOX, &Resp)) {
      return FALSE;
    }
    if ((Resp & BIT63) == 0ULL) {
      break;
    }
    CpuPause ();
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

// Generic unlocked CPU active-core turbo ratio limit programming for ANY
// unlocked Haswell-EP (0x306F2) or Broadwell-EP (0x406F1) processor.
// Determines active core count, OC_BINS ceiling, and semaphore MSR dynamically
// from silicon registers (never hardcodes CPU model or core count).
STATIC
VOID
ApplyUnlockedRatios (
  IN OUT T5810_DXE_CTX           *Ctx,
  IN     CONST T5810_OC_PROFILE  *Prof
  )
{
  T5810_CPU_ARCHETYPE  Arch;
  UINT64               PlatMsr;
  UINT64               FlexMsr;
  UINT64               CoreThreadMsr;
  UINT64               Old1AD;
  UINT64               Old1AE;
  UINT64               Old1AF;
  UINT64               Old1AC;
  UINT64               Target1AD;
  UINT64               Target1AE;
  UINT64               Target1AF;
  UINT64               Target1AC;
  UINT64               Readback;
  UINT8                OcBins;
  UINT8                MinRatio;
  UINT8                MaxAllowed;
  UINT8                TargetRatio;
  UINTN                ActiveCores;
  UINTN                MaxArchCores;
  UINTN                CoreIdx;
  BOOLEAN              IsBroadwell;
  BOOLEAN              Need1AE;
  BOOLEAN              Need1AFData;

  Ctx->Status.CoreRatioState = T5810_STATE_UNKNOWN;
  if (Prof->CoreMaxOcRatio == 0U || Ctx->TurboActive) {
    Ctx->Status.CoreRatioState = T5810_STATE_VERIFIED;
    return;
  }

  Arch = Ctx->Status.CpuArchetype;
  if (Arch != T5810_CPU_UNLOCKED_V3 && Arch != T5810_CPU_UNLOCKED_V4) {
    Ctx->Status.CoreRatioState = T5810_STATE_UNSUPPORTED;
    return;
  }

  if (!T5810HwReadMsr64 (MSR_PLATFORM_INFO, &PlatMsr) ||
      !T5810HwReadMsr64 (MSR_FLEX_RATIO, &FlexMsr) ||
      !T5810HwReadMsr64 (MSR_TURBO_RATIO_LIMIT, &Old1AD))
  {
    Ctx->Status.CoreRatioState = T5810_STATE_UNSUPPORTED;
    return;
  }

  Ctx->Status.Msr1ADBefore = Old1AD;
  Ctx->Status.Msr1ADAfter  = Old1AD;

  // Require PRG_TURBO_RATIO (MSR 0xCE[28]), OC_LOCK==0 (MSR 0x194[20]), and OC_BINS > 0.
  OcBins = (UINT8)((FlexMsr >> 17) & 0x07U);
  if ((PlatMsr & BIT28) == 0ULL || (FlexMsr & BIT20) != 0ULL || OcBins == 0U) {
    Ctx->Status.CoreRatioState = T5810_STATE_LOCKED;
    return;
  }

  MinRatio = (UINT8)((PlatMsr >> 40) & 0xFFU);
  if (MinRatio < 12U) {
    MinRatio = 12U;
  }
  if (OcBins == 7U) {
    MaxAllowed = 80U;
  } else {
    UINT32  Stock1C = (UINT32)(Old1AD & 0xFFU);
    UINT32  Cap     = Stock1C + (UINT32)OcBins;
    MaxAllowed = (UINT8)((Cap > 80U) ? 80U : Cap);
  }

  TargetRatio = Prof->CoreMaxOcRatio;
  if (TargetRatio < MinRatio || TargetRatio > MaxAllowed) {
    Ctx->Status.CoreRatioState = T5810_STATE_LOCKED;
    return;
  }

  IsBroadwell  = (BOOLEAN)(Ctx->Caps.CpuSignature == T5810_CPUID_BROADWELL_EP_V4);
  MaxArchCores = IsBroadwell ? 24U : 18U;
  ActiveCores  = 0;
  if (T5810HwReadMsr64 (MSR_CORE_THREAD_COUNT, &CoreThreadMsr)) {
    ActiveCores = (UINTN)((CoreThreadMsr >> 16) & 0xFFFFU);
  }
  if (ActiveCores == 0U || ActiveCores > MaxArchCores) {
    ActiveCores = Ctx->Caps.PackageCores;
  }
  if (ActiveCores == 0U || ActiveCores > MaxArchCores) {
    ActiveCores = 8U;
  }

  // Pack TargetRatio into active-core bytes of 0x1AD (1..8C), 0x1AE (9..16C), 0x1AF (17..18C/24C),
  // preserving unused upper bytes untouched.
  Target1AD = Old1AD;
  for (CoreIdx = 0; CoreIdx < ActiveCores && CoreIdx < 8U; CoreIdx++) {
    UINTN  Shift = CoreIdx * 8U;
    Target1AD = (Target1AD & ~(0xFFULL << Shift)) | ((UINT64)TargetRatio << Shift);
  }

  Need1AE     = (BOOLEAN)(ActiveCores > 8U);
  Need1AFData = (BOOLEAN)(ActiveCores > 16U);
  Old1AE      = 0ULL;
  Target1AE   = 0ULL;
  if (Need1AE) {
    if (!T5810HwReadMsr64 (MSR_TURBO_RATIO_LIMIT1, &Old1AE)) {
      Ctx->Status.CoreRatioState = T5810_STATE_UNSUPPORTED;
      return;
    }
    Target1AE = Old1AE;
    for (CoreIdx = 8U; CoreIdx < ActiveCores && CoreIdx < 16U; CoreIdx++) {
      UINTN  Shift = (CoreIdx - 8U) * 8U;
      Target1AE = (Target1AE & ~(0xFFULL << Shift)) | ((UINT64)TargetRatio << Shift);
    }
  }

  Old1AF    = 0ULL;
  Target1AF = 0ULL;
  Old1AC    = 0ULL;
  Target1AC = 0ULL;
  if (!IsBroadwell || Need1AFData) {
    if (!T5810HwReadMsr64 (MSR_TURBO_RATIO_LIMIT2, &Old1AF)) {
      Ctx->Status.CoreRatioState = T5810_STATE_UNSUPPORTED;
      return;
    }
    Target1AF = Old1AF;
    if (Need1AFData) {
      for (CoreIdx = 16U; CoreIdx < ActiveCores && CoreIdx < MaxArchCores; CoreIdx++) {
        UINTN  Shift = (CoreIdx - 16U) * 8U;
        Target1AF = (Target1AF & ~(0xFFULL << Shift)) | ((UINT64)TargetRatio << Shift);
      }
    }
    if (!IsBroadwell) {
      // Haswell-EP (0x306F2): MSR 0x1AF[63] latches ratio updates in PCU (PpmInitialize FUN_00002278).
      Target1AF |= BIT63;
    }
  }

  if (IsBroadwell) {
    if (!T5810HwReadMsr64 (MSR_TURBO_RATIO_LIMIT3, &Old1AC)) {
      Ctx->Status.CoreRatioState = T5810_STATE_UNSUPPORTED;
      return;
    }
    // Broadwell-EP (0x406F1): MSR 0x1AC[63] latches ratio updates in PCU (PpmInitialize FUN_00002278).
    Target1AC = Old1AC | BIT63;
  }

  if (!T5810HwWriteMsr64 (MSR_TURBO_RATIO_LIMIT, Target1AD)) {
    Ctx->Status.CoreRatioState = T5810_STATE_LOCKED;
    return;
  }
  if (Need1AE && !T5810HwWriteMsr64 (MSR_TURBO_RATIO_LIMIT1, Target1AE)) {
    Ctx->Status.CoreRatioState = T5810_STATE_LOCKED;
    return;
  }
  if ((!IsBroadwell || Need1AFData) && !T5810HwWriteMsr64 (MSR_TURBO_RATIO_LIMIT2, Target1AF)) {
    Ctx->Status.CoreRatioState = T5810_STATE_LOCKED;
    return;
  }
  if (IsBroadwell && !T5810HwWriteMsr64 (MSR_TURBO_RATIO_LIMIT3, Target1AC)) {
    Ctx->Status.CoreRatioState = T5810_STATE_LOCKED;
    return;
  }

  // Verify ratio bytes on readback (mask semaphore bit 63 because silicon PCU may auto-clear it).
  if (!T5810HwReadMsr64 (MSR_TURBO_RATIO_LIMIT, &Readback)) {
    Ctx->Status.CoreRatioState = T5810_STATE_MISMATCH;
    return;
  }
  Ctx->Status.Msr1ADAfter = Readback;
  if (Readback != Target1AD) {
    Ctx->Status.CoreRatioState = T5810_STATE_MISMATCH;
    return;
  }
  if (Need1AE && (!T5810HwReadMsr64 (MSR_TURBO_RATIO_LIMIT1, &Readback) || Readback != Target1AE)) {
    Ctx->Status.CoreRatioState = T5810_STATE_MISMATCH;
    return;
  }
  if ((!IsBroadwell || Need1AFData) &&
      (!T5810HwReadMsr64 (MSR_TURBO_RATIO_LIMIT2, &Readback) ||
       (Readback & ~BIT63) != (Target1AF & ~BIT63)))
  {
    Ctx->Status.CoreRatioState = T5810_STATE_MISMATCH;
    return;
  }

  // Queue S3 IA32 MSR replay in programming order (ratios first, semaphore latch last).
  T5810S3QueueMsrWrite (Ctx, MSR_TURBO_RATIO_LIMIT, Target1AD);
  if (Need1AE) {
    T5810S3QueueMsrWrite (Ctx, MSR_TURBO_RATIO_LIMIT1, Target1AE);
  }
  if (!IsBroadwell || Need1AFData) {
    T5810S3QueueMsrWrite (Ctx, MSR_TURBO_RATIO_LIMIT2, Target1AF);
  }
  if (IsBroadwell) {
    T5810S3QueueMsrWrite (Ctx, MSR_TURBO_RATIO_LIMIT3, Target1AC);
  }

  // If no Core FIVR voltage change will touch Domain 0, also synchronize OC Mailbox
  // Domain 0 MaxOcRatio bits [7:0] while preserving existing voltage bits [31:8].
  if (Prof->CoreOffsetMv == 0 && Prof->CoreVoltOverrideMv == 0U) {
    UINT32  CurData = 0;
    UINT8   Comp    = 0xFFU;
    if (OcMailboxTransact (OC_MAILBOX_CMD_READ_VOLTAGE, OC_DOMAIN_IA_CORE, 0U, &CurData, &Comp) && Comp == 0U) {
      UINT32  NewData = (CurData & ~0xFFU) | (UINT32)TargetRatio;
      if (NewData != CurData &&
          OcMailboxTransact (OC_MAILBOX_CMD_WRITE_VOLTAGE, OC_DOMAIN_IA_CORE, NewData, NULL, &Comp) &&
          Comp == 0U)
      {
        T5810S3QueueMsrWrite (
          Ctx,
          MSR_OC_MAILBOX,
          BIT63 | ((UINT64)OC_DOMAIN_IA_CORE << 40) | ((UINT64)OC_MAILBOX_CMD_WRITE_VOLTAGE << 32) | (UINT64)NewData
          );
      }
    }
  }

  Ctx->Status.CoreRatioState = T5810_STATE_VERIFIED;
}

STATIC
VOID
ApplyPowerLimits (
  IN OUT T5810_DXE_CTX           *Ctx,
  IN     CONST T5810_OC_PROFILE  *Prof
  )
{
  UINT64  UnitMsr;
  UINT64  Cur;
  UINT64  Target;
  UINT64  Readback;
  UINT64  RaplAddr;
  UINT32  PowerUnitDiv;
  UINT32  RawPl1;
  UINT32  RawPl2;

  Ctx->Status.PowerLimitState = T5810_STATE_UNKNOWN;
  if (Prof->Pl1Watts == 0U && Prof->Pl2Watts == 0U) {
    Ctx->Status.PowerLimitState = T5810_STATE_VERIFIED;
    return;
  }

  if (!T5810HwReadMsr64 (MSR_PKG_POWER_LIMIT, &Cur)) {
    Ctx->Status.PowerLimitState = T5810_STATE_UNSUPPORTED;
    return;
  }
  Ctx->Status.Msr610Before = Cur;
  Ctx->Status.Msr610After  = Cur;

  // Respect hardware lock bit 63.
  if ((Cur & BIT63) != 0ULL) {
    Ctx->Status.PowerLimitState = T5810_STATE_LOCKED;
    return;
  }

  if (!T5810HwReadMsr64 (MSR_RAPL_POWER_UNIT, &UnitMsr)) {
    Ctx->Status.PowerLimitState = T5810_STATE_UNSUPPORTED;
    return;
  }
  PowerUnitDiv = 1U << (UINT32)(UnitMsr & 0x0FU);
  if (Prof->Pl1Watts * PowerUnitDiv > 0x7FFFU || Prof->Pl2Watts * PowerUnitDiv > 0x7FFFU) {
    Ctx->Status.PowerLimitState = T5810_STATE_LOCKED;
    return;
  }

  Target = Cur;
  if (Prof->Pl1Watts != 0U) {
    UINT16  ClampedPl1 = Prof->Pl1Watts;
    if (ClampedPl1 > T5810_MAX_PL1_WATTS) {
      ClampedPl1 = T5810_MAX_PL1_WATTS;
    }
    RawPl1 = ((UINT32)ClampedPl1 * PowerUnitDiv) & 0x7FFFU;
    Target = (Target & ~0x7FFFULL) | (UINT64)RawPl1 | BIT15;
  }
  if (Prof->Pl2Watts != 0U) {
    UINT16  ClampedPl2 = Prof->Pl2Watts;
    if (ClampedPl2 > T5810_MAX_PL2_WATTS) {
      ClampedPl2 = T5810_MAX_PL2_WATTS;
    }
    RawPl2 = ((UINT32)ClampedPl2 * PowerUnitDiv) & 0x7FFFU;
    Target = (Target & ~(0x7FFFULL << 32)) | ((UINT64)RawPl2 << 32) | BIT47;
  }

  if (!T5810HwWriteMsr64 (MSR_PKG_POWER_LIMIT, Target)) {
    Ctx->Status.PowerLimitState = T5810_STATE_LOCKED;
    return;
  }

  if (T5810HwReadMsr64 (MSR_PKG_POWER_LIMIT, &Readback)) {
    Ctx->Status.Msr610After = Readback;
    if (Readback == Target) {
      Ctx->Status.PowerLimitState = T5810_STATE_VERIFIED;
      // Dynamically resolve PCU RAPL MMIO mirror (e.g. 0xDFFF00E8 on A34).
      // Grantley PCU enforces min(MSR 0x610, CSR PACKAGE_RAPL_LIMIT), so update
      // both live MMIO mirror (on native hardware) and S3 replay when resolved.
      RaplAddr = 0ULL;
      if (T5810ResolveRaplMirror (&Ctx->Caps, &RaplAddr)) {
        Ctx->Status.RaplMirrorAddr = RaplAddr;
       #if T5810_OVMF_MOCK_BUILD == 0 && T5810_ALLOW_REAL_HW_APPLY != 0
        {
          volatile UINT32  *LoReg = (volatile UINT32 *)(UINTN)RaplAddr;
          volatile UINT32  *HiReg = (volatile UINT32 *)(UINTN)(RaplAddr + 4ULL);
          if ((*HiReg & BIT31) == 0U) {
            *LoReg = (UINT32)(Target & 0xFFFFFFFFULL);
            *HiReg = (UINT32)(Target >> 32);
            Ctx->Status.HwWriteCount += 2U;
          }
        }
       #endif
        if (!mRaplS3Recorded || mRaplS3LastVal != Target) {
          T5810S3RecordMemWrite32 (Ctx, RaplAddr, (UINT32)(Target & 0xFFFFFFFFULL));
          T5810S3RecordMemWrite32 (Ctx, RaplAddr + 4ULL, (UINT32)(Target >> 32));
          mRaplS3Recorded = TRUE;
          mRaplS3LastVal  = Target;
        }
      }
      T5810S3QueueMsrWrite (Ctx, MSR_PKG_POWER_LIMIT, Target);
      return;
    }
  }

  Ctx->Status.PowerLimitState = T5810_STATE_MISMATCH;
}

STATIC
VOID
ApplyCurrentLimit (
  IN OUT T5810_DXE_CTX           *Ctx,
  IN     CONST T5810_OC_PROFILE  *Prof
  )
{
  UINT64  Cur;
  UINT64  Target;
  UINT64  Readback;

  Ctx->Status.CurrentLimitState = T5810_STATE_UNKNOWN;
  if (Prof->CurrentLimitRaw == 0U) {
    Ctx->Status.CurrentLimitState = T5810_STATE_VERIFIED;
    return;
  }

  if (Ctx->Caps.IsXeonSku && Prof->CurrentLimitRaw > T5810_MAX_CURRENT_RAW_XEON) {
    Ctx->Status.CurrentLimitState = T5810_STATE_LOCKED;
    return;
  }

  if (!T5810HwReadMsr64 (MSR_VR_CURRENT_CONFIG, &Cur)) {
    Ctx->Status.CurrentLimitState = T5810_STATE_UNSUPPORTED;
    return;
  }
  Ctx->Status.Msr601Before = Cur;
  Ctx->Status.Msr601After  = Cur;

  // Respect hardware lock bit 31 (MSR 0x601[31]).
  if ((Cur & BIT31) != 0ULL) {
    Ctx->Status.CurrentLimitState = T5810_STATE_LOCKED;
    return;
  }

  // Preserve PSI thresholds in [63:32] and other flags in [30:13]; update [12:0] (1/8 A step).
  Target = (Cur & ~0x1FFFULL) | (UINT64)(Prof->CurrentLimitRaw & 0x1FFFU);
  if (!T5810HwWriteMsr64 (MSR_VR_CURRENT_CONFIG, Target)) {
    Ctx->Status.CurrentLimitState = T5810_STATE_LOCKED;
    return;
  }

  if (T5810HwReadMsr64 (MSR_VR_CURRENT_CONFIG, &Readback)) {
    Ctx->Status.Msr601After = Readback;
    if ((Readback & 0x1FFFULL) == (Target & 0x1FFFULL)) {
      Ctx->Status.CurrentLimitState = T5810_STATE_VERIFIED;
      T5810S3QueueMsrWrite (Ctx, MSR_VR_CURRENT_CONFIG, Target);
      return;
    }
  }

  Ctx->Status.CurrentLimitState = T5810_STATE_MISMATCH;
}

STATIC
VOID
ApplyRingRatios (
  IN OUT T5810_DXE_CTX           *Ctx,
  IN     CONST T5810_OC_PROFILE  *Prof
  )
{
  UINT64  Cur;
  UINT64  Target;
  UINT64  Readback;
  UINT8   MinRatio;
  UINT8   MaxRatio;

  Ctx->Status.RingRatioState = T5810_STATE_UNKNOWN;
  if (Prof->ClrMinRatio == 0U && Prof->ClrMaxOcRatio == 0U) {
    Ctx->Status.RingRatioState = T5810_STATE_VERIFIED;
    return;
  }

  if (!T5810HwReadMsr64 (MSR_UNCORE_RATIO_LIMIT, &Cur)) {
    Ctx->Status.RingRatioState = T5810_STATE_UNSUPPORTED;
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
  if (!T5810HwWriteMsr64 (MSR_UNCORE_RATIO_LIMIT, Target)) {
    Ctx->Status.RingRatioState = T5810_STATE_LOCKED;
    return;
  }

  if (T5810HwReadMsr64 (MSR_UNCORE_RATIO_LIMIT, &Readback)) {
    Ctx->Status.Msr620After = Readback;
    if ((Readback & 0x7F7FULL) == (Target & 0x7F7FULL)) {
      Ctx->Status.RingRatioState = T5810_STATE_VERIFIED;
      T5810S3QueueMsrWrite (Ctx, MSR_UNCORE_RATIO_LIMIT, Target);
      return;
    }
  }

  Ctx->Status.RingRatioState = T5810_STATE_MISMATCH;
}

STATIC
VOID
ApplyFivrOffsets (
  IN OUT T5810_DXE_CTX           *Ctx,
  IN     CONST T5810_OC_PROFILE  *Prof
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
    Ctx->Status.FivrState = T5810_STATE_VERIFIED;
    return;
  }

  // Check MSR 0x194[20] OC_LOCK before touching MSR 0x150.
  if (!T5810HwReadMsr64 (MSR_FLEX_RATIO, &FlexMsr) || ((FlexMsr & BIT20) != 0ULL)) {
    Ctx->Status.FivrState = T5810_STATE_LOCKED;
    return;
  }

  for (Idx = 0; Idx < 4U; Idx++) {
    UINT32  Payload;
    UINT32  CurData;
    UINT32  ReadData;
    UINT32  RatioBits;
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

    // Reject an unrepresentable request before packing. Never silently saturate it.
    if (OffMv < T5810_MIN_FIVR_OFFSET_MV || OffMv > T5810_MAX_FIVR_OFFSET_MV) {
      AllVerified = FALSE;
      continue;
    }
    if (Domains[Idx] == OC_DOMAIN_IA_CORE && OvrMv > T5810_MAX_CORE_OVERRIDE_MV) {
      AllVerified = FALSE;
      continue;
    }
    if (Domains[Idx] == OC_DOMAIN_RING_CLR && OvrMv > T5810_MAX_CLR_OVERRIDE_MV) {
      AllVerified = FALSE;
      continue;
    }

    // Preserve existing MaxOcRatio bits [7:0] on Core (0) and Ring/CLR (2) per A34 OcInit.
    // Domains 3 (Uncore/SA) and 4 (Analog IO) keep bits [7:0] = 0.
    RatioBits = 0U;
    if (Domains[Idx] == OC_DOMAIN_IA_CORE || Domains[Idx] == OC_DOMAIN_RING_CLR) {
      CurData = 0U;
      Comp    = 0xFFU;
      if (OcMailboxTransact (OC_MAILBOX_CMD_READ_VOLTAGE, Domains[Idx], 0U, &CurData, &Comp) && Comp == 0U) {
        RatioBits = CurData & 0xFFU;
      }
      if (Domains[Idx] == OC_DOMAIN_IA_CORE) {
        if (Ctx->TurboActive) {
          RatioBits = Ctx->TurboRatio;
        } else if (Prof->CoreMaxOcRatio != 0U) {
          RatioBits = Prof->CoreMaxOcRatio;
        }
      } else if (Domains[Idx] == OC_DOMAIN_RING_CLR && Prof->ClrMaxOcRatio != 0U) {
        RatioBits = Prof->ClrMaxOcRatio & 0x7FU;
      }
    }

    // MSR 0x150 Voltage Target format:
    //   [31:21] = Signed 11-bit offset (S11.0.10)
    //   [20]    = Voltage Mode (0 = Adaptive, 1 = Override)
    //   [19:8]  = Unsigned 12-bit override target (U12.2.10) when Mode==1
    //   [7:0]   = MaxOcRatio (Core / Ring domains; 0 on SA / Analog IO)
    Payload = (EncodeFivrOffsetS11 (OffMv) << 21) | RatioBits;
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
      Ctx->Status.FivrDomains[Idx].ReadbackRatio      = (UINT8)(ReadData & 0xFFU);

      if ((ReadData & BIT20) == (Payload & BIT20) &&
          ABS ((INT32)RbOff - OffMv) <= 2 && ABS ((INT32)RbOvr - OvrMv) <= 2)
      {
        Ctx->Status.FivrDomains[Idx].Verified = 1U;
        // Replay only verified voltage transactions.
        T5810S3QueueMsrWrite (
          Ctx,
          MSR_OC_MAILBOX,
          BIT63 | ((UINT64)Domains[Idx] << 40) | ((UINT64)OC_MAILBOX_CMD_WRITE_VOLTAGE << 32) | (UINT64)Payload
          );
        if (Ctx->TurboActive) {
          T5810S3QueueMsrWrite (
            Ctx,
            MSR_OC_MAILBOX,
            BIT63 | ((UINT64)Domains[Idx] << 40) | ((UINT64)OC_MAILBOX_CMD_READ_VOLTAGE << 32)
            );
        }
      } else {
        AllVerified = FALSE;
      }
    } else {
      AllVerified = FALSE;
    }
  }

  Ctx->Status.FivrState = AllVerified ? T5810_STATE_VERIFIED : T5810_STATE_MISMATCH;
}

STATIC
VOID
ApplySvidVccin (
  IN OUT T5810_DXE_CTX           *Ctx,
  IN     CONST T5810_OC_PROFILE  *Prof
  )
{
  UINT64               FlexMsr;
  UINT32               Payload;
  UINT32               ReadData;
  UINT8                Comp;
  UINT16               RbMv;
  T5810_CPU_ARCHETYPE  Arch;

  Ctx->Status.SvidVccinState       = T5810_STATE_UNKNOWN;
  Ctx->Status.SvidVccinRequestedMv = Prof->SvidVccinOverrideMv;
  Ctx->Status.SvidVccinReadbackMv  = 0U;

  if (Prof->SvidVccinOverrideMv == 0U) {
    Ctx->Status.SvidVccinState = T5810_STATE_VERIFIED;
    return;
  }

  Arch = Ctx->Status.CpuArchetype;
  if (Arch != T5810_CPU_UNLOCKED_V3 && Arch != T5810_CPU_UNLOCKED_V4) {
    Ctx->Status.SvidVccinState = T5810_STATE_UNSUPPORTED;
    return;
  }

  if (Prof->SvidVccinOverrideMv > T5810_MAX_FIVR_TARGET_MV) {
    Ctx->Status.SvidVccinState = T5810_STATE_LOCKED;
    return;
  }

  if (!T5810HwReadMsr64 (MSR_FLEX_RATIO, &FlexMsr) || ((FlexMsr & BIT20) != 0ULL)) {
    Ctx->Status.SvidVccinState = T5810_STATE_LOCKED;
    return;
  }

  // MSR 0x150 Cmd 0x13 Domain 0 (verified in A34 OcInit):
  //   [31]   = SVID disable (0 = enabled)
  //   [11:0] = SVID VCCIN voltage target (U12.2.10)
  Payload  = EncodeFivrOverrideU12 (Prof->SvidVccinOverrideMv) & 0xFFFU;
  Comp     = 0xFFU;
  ReadData = 0U;
  if (!OcMailboxTransact (OC_MAILBOX_CMD_WRITE_SVID, OC_DOMAIN_IA_CORE, Payload, &ReadData, &Comp) || Comp != 0U) {
    Ctx->Status.SvidVccinState = T5810_STATE_MISMATCH;
    return;
  }

  if (OcMailboxTransact (OC_MAILBOX_CMD_READ_SVID, OC_DOMAIN_IA_CORE, 0U, &ReadData, &Comp) && Comp == 0U) {
    RbMv = DecodeFivrOverrideU12 (ReadData & 0xFFFU);
    Ctx->Status.SvidVccinReadbackMv = RbMv;
    if ((ReadData & BIT31) == 0U && ABS ((INT32)RbMv - (INT32)Prof->SvidVccinOverrideMv) <= 2) {
      Ctx->Status.SvidVccinState = T5810_STATE_VERIFIED;
      T5810S3QueueMsrWrite (
        Ctx,
        MSR_OC_MAILBOX,
        BIT63 | ((UINT64)OC_DOMAIN_IA_CORE << 40) | ((UINT64)OC_MAILBOX_CMD_WRITE_SVID << 32) | (UINT64)Payload
        );
      return;
    }
  }

  Ctx->Status.SvidVccinState = T5810_STATE_MISMATCH;
}

VOID
T5810OcEngineApply (
  IN OUT T5810_DXE_CTX  *Ctx
  )
{
  EFI_STATUS              Status;
  CONST CHAR8             *RejectReason;
  CONST T5810_OC_PROFILE  *Prof;

  Prof         = &Ctx->ModConfig.ActiveSettings;
  RejectReason = NULL;

  // Validate profile against T5810ConfigLib bounds & CPU archetype before ANY write.
  Status = T5810ModConfigValidateProfile (Prof, &Ctx->Caps, &RejectReason);
  if (EFI_ERROR (Status)) {
    Ctx->Status.ProfileValid      = FALSE;
    Ctx->Status.CoreRatioState    = T5810_STATE_LOCKED;
    Ctx->Status.PowerLimitState   = T5810_STATE_LOCKED;
    Ctx->Status.CurrentLimitState = T5810_STATE_LOCKED;
    Ctx->Status.RingRatioState    = T5810_STATE_LOCKED;
    Ctx->Status.FivrState         = T5810_STATE_LOCKED;
    Ctx->Status.SvidVccinState    = T5810_STATE_LOCKED;
    Ctx->Status.TbuV3State        = T5810_STATE_LOCKED;
    CopyAsciiTrunc (
      Ctx->Status.ProfileRejectReason,
      sizeof (Ctx->Status.ProfileRejectReason),
      (RejectReason != NULL) ? RejectReason : "Profile rejected by T5810ConfigLib bounds"
      );
    return;
  }

  Ctx->Status.ProfileValid = TRUE;
  CopyAsciiTrunc (Ctx->Status.ProfileRejectReason, sizeof (Ctx->Status.ProfileRejectReason), "OK");

  // On EndOfDxe re-apply (when not in locked-v3 TBU mode whose early queue carries
  // TBU's own MSR 0x1AD..0x1AF sequence), reset queued MSRs so the NVS thunk stays
  // deduplicated with final post-PpmInitialize values.
  if (Ctx->EndOfDxePass && !Ctx->TurboActive) {
    T5810S3ResetMsrQueue ();
  }

  // Record audit marker in S3 boot script before any replay writes (idempotent).
  T5810S3RecordInfoMarker (Ctx, "T5810MOD-P4V1");

  // 1. Power limits (MSR 0x610 + dynamic PCU RAPL MMIO mirror & S3 replay)
  ApplyPowerLimits (Ctx, Prof);

  // 2. VR current limit (MSR 0x601)
  ApplyCurrentLimit (Ctx, Prof);

  // 3. Uncore/Ring ratio limits (MSR 0x620)
  ApplyRingRatios (Ctx, Prof);

  // 4. Generic unlocked CPU active-core turbo ratios (MSR 0x1AD/0x1AE/0x1AF/0x1AC)
  ApplyUnlockedRatios (Ctx, Prof);

  // 5. SVID VCCIN override (MSR 0x150 Cmd 0x12/0x13 — before FIVR core voltage bumps)
  ApplySvidVccin (Ctx, Prof);

  // 6. FIVR voltage offsets & overrides (MSR 0x150 Cmd 0x10/0x11 + readback verify)
  ApplyFivrOffsets (Ctx, Prof);

#if !T5810_WITH_TBU
  Ctx->Status.TbuV3State = T5810_STATE_UNSUPPORTED;
  CopyAsciiTrunc (Ctx->Status.TbuReason, sizeof (Ctx->Status.TbuReason), "Disabled in NoTBU");
#endif
}
